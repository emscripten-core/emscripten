/* ----------------------------------------------------------------------------
Copyright (c) 2019-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/
#include "mimalloc.h"
#include "mimalloc/prim/prim-tls.h"
#include "mimalloc/util/stats.h"
#include "mimalloc/alloc/alloc.h"
#include "mimalloc/alloc/page.h"
#include "mimalloc/profile/sample-guarded.h"
#include "mimalloc/profile/sample-profile.h"
#include "mimalloc/prim/os.h"   // _mi_os_is_elevated

//----------------------------------------------------------------------------
// General sampled allocation (called from `alloc/alloc-generic.c:mi_malloc_generic_fallback`)
// This is for both guarded and profiled sampling
//----------------------------------------------------------------------------

size_t _mi_theap_update_sample_rate(mi_theap_t* theap) {
  const size_t old_sample_rate = theap->sample_rate;
  size_t sample_rate = theap->guarded_sample_rate;
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    const size_t rate = theap->profilers[i].sample_rate;
    if (rate!=0 && (sample_rate==0 || rate < sample_rate)) { sample_rate = rate; }
  }
  theap->sample_rate = sample_rate;
  if (theap->sample_countdown > theap->sample_rate) {
    theap->sample_countdown = theap->sample_rate;  // todo: adjust difference?
  }
  return old_sample_rate;
}

// Restart the sample countdown at the nearest profile or guarded countdown.
// These bytes are counted down from all in advance, so the next sample only counts the bytes beyond it.
static void mi_theap_sample_countdown_restart(mi_theap_t* theap) {
  size_t countdown = theap->sample_rate;
  if (theap->guarded_sample_rate!=0 && theap->guarded_sample_countdown < countdown) { countdown = theap->guarded_sample_countdown; }
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    const mi_theap_profiler_t* const tp = &theap->profilers[i];
    if (tp->sample_rate!=0 && tp->sample_countdown < countdown) { countdown = tp->sample_countdown; }
  }
  if (theap->guarded_sample_rate!=0) { theap->guarded_sample_countdown -= countdown; }
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_theap_profiler_t* const tp = &theap->profilers[i];
    if (tp->sample_rate!=0) { tp->sample_countdown -= countdown; }
  }
  theap->sample_countdown = countdown;
}

// Count the requested bytes down from a derived countdown; returns the bytes beyond the countdown (and a sample is due if this is not 0).
static uint64_t mi_sample_countdown_sub(size_t rate, size_t* countdown, uint64_t requested) {
  mi_assert_internal(rate!=0 || *countdown==0);
  if (rate==0) return 0;
  if (requested <= *countdown) { *countdown -= (size_t)requested; return 0; }
  return requested - *countdown;
}

// The bytes beyond a derived countdown that were counted in a batch before this allocation (and count towards the next sample).
// This is at most the `rate` so any bytes beyond that are attributed to the current sample (instead of being lost).
static uint64_t mi_sample_carry(uint64_t excess, size_t req_size, size_t rate) {
  const uint64_t carry = (excess > req_size ? excess - req_size : 0);
  return (carry < rate ? carry : rate);
}

static size_t mi_sample_countdown_next(size_t rate, uint64_t carry) {
  return (carry < rate ? rate - (size_t)carry : 0);
}

// The sampling state after counting a sampled allocation against the derived countdowns
typedef struct mi_sample_due_s {
  uint64_t profile_requested[MI_PROFILERS_MAX];  // the requested bytes since the last sample for each due profiler (or 0 if not due)
  uint64_t profile_carry[MI_PROFILERS_MAX];
  uint64_t guarded_excess;                       // a guarded sample is due if this is not 0
  bool     profile_due;
} mi_sample_due_t;

// Count `req_size` against the derived countdowns (called when the theap sample countdown < req_size).
static void mi_theap_sample_count(mi_theap_t* theap, size_t req_size, mi_sample_due_t* due) {
  // the requested bytes beyond the countdown (which was already counted down from the derived countdowns at restart)
  const uint64_t requested = (uint64_t)(req_size - theap->sample_countdown) + theap->sample_requested;
  theap->sample_countdown = 0;
  theap->sample_requested = 0;

  // update the derived countdowns; a sample is due if the requested bytes exceed its countdown
  due->guarded_excess = mi_sample_countdown_sub(theap->guarded_sample_rate, &theap->guarded_sample_countdown, requested);
  due->profile_due = false;
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_theap_profiler_t* const tp = &theap->profilers[i];
    const uint64_t since_last = (uint64_t)(tp->sample_rate - tp->sample_countdown) + requested;
    const uint64_t excess = mi_sample_countdown_sub(tp->sample_rate, &tp->sample_countdown, requested);
    due->profile_carry[i] = mi_sample_carry(excess, req_size, tp->sample_rate);
    due->profile_requested[i] = (excess > 0 ? since_last - due->profile_carry[i] : 0);
    due->profile_due = (due->profile_due || excess > 0);
  }
}

// Restart the countdowns of the due profilers after a profiled sample (and retry a due guarded sample at the next allocation)
static void mi_theap_sample_profiled(mi_theap_t* theap, const mi_sample_due_t* due) {
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_theap_profiler_t* const tp = &theap->profilers[i];
    if (due->profile_requested[i]!=0) { tp->sample_countdown = mi_sample_countdown_next(tp->sample_rate, due->profile_carry[i]); }
  }
  if (due->guarded_excess > 0) { theap->guarded_sample_countdown = 0; }
}

static void* mi_theap_malloc_profiled(mi_theap_t* theap, size_t size, const uint64_t* requested_since_last_sample, mi_singleton_align_t singleton_align, mi_page_t** ppage);

// Called when the theap sample countdown <= req_size; should call guarded or profiled allocation.
static void* mi_theap_malloc_sampled_ex(mi_theap_t* theap, size_t req_size, mi_singleton_align_t singleton_align, mi_page_t** ppage)
{
  // the size has not yet been counted against the countdown (and does not include MI_PADDING_SIZE)
  mi_assert_internal(req_size <= MI_MAX_ALLOC_SIZE);
  mi_assert_internal((theap->sample_countdown==SIZE_MAX && _mi_is_empty_theap(theap)) ||
                     (theap->sample_countdown <= MI_SAMPLE_COUNTDOWN_MAX && theap->sample_countdown < req_size));
  const size_t size = req_size + MI_PADDING_SIZE;

  // handle empty theap and disabled sampling
  if (theap->sample_rate==0) {
    if (!_mi_is_empty_theap(theap)) {                    // avoid writing to the initial empty theap
      theap->sample_countdown = MI_SAMPLE_COUNTDOWN_MAX; // avoid the sampling path for a long time
    }
    return _mi_malloc_generic_no_sample(theap,size,singleton_align,ppage);
  }
  // never sample allocations made by a profiler `on_alloc` callback (e.g. by `backtrace`) to avoid recursion
  if mi_unlikely(mi_theap_tld(theap)->in_profiler) {
    return _mi_malloc_generic_no_sample(theap,size,singleton_align,ppage);
  }

  mi_assert_internal(!_mi_is_empty_theap(theap));
  mi_assert_internal(req_size <= SIZE_MAX/2);
  mi_assert_internal(theap->sample_rate > 0);
  mi_assert_internal(theap->sample_rate <= SIZE_MAX/2);
  mi_assert_internal(theap->sample_rate >= theap->sample_countdown);

  mi_sample_due_t due;
  mi_theap_sample_count(theap, req_size, &due);
  void* p;
  if (due.profile_due) {
    p = mi_theap_malloc_profiled(theap,size,due.profile_requested,singleton_align,ppage);  // can update the profile sample rates
    mi_theap_sample_profiled(theap, &due);
  }
  else if (due.guarded_excess > 0) {
    if (mi_singleton_is_none(singleton_align) && req_size >= theap->guarded_size_min && req_size <= theap->guarded_size_max) {
      p = _mi_theap_malloc_guarded(theap,size,mi_singleton_align_zero(singleton_align),ppage);
      theap->guarded_sample_countdown = mi_sample_countdown_next(theap->guarded_sample_rate, mi_sample_carry(due.guarded_excess, req_size, theap->guarded_sample_rate));
    }
    else {
      p = _mi_malloc_generic_no_sample(theap,size,singleton_align,ppage);
      theap->guarded_sample_countdown = 0;  // retry at the next allocation
    }
  }
  else {
    p = _mi_malloc_generic_no_sample(theap,size,singleton_align,ppage);
  }
  mi_theap_sample_countdown_restart(theap);
  return p;
}

mi_decl_noinline mi_decl_restrict void* _mi_theap_malloc_sampled(mi_theap_t* theap, size_t req_size, mi_singleton_align_t singleton_align, mi_page_t** ppage) mi_attr_noexcept
{
  void* const p = mi_theap_malloc_sampled_ex(theap, req_size, singleton_align, ppage);
  if mi_unlikely(p==NULL) { errno = ENOMEM; }  // as in `alloc/alloc-generic.c:mi_malloc_generic_fallback`
  return p;
}

//----------------------------------------------------------------------------
// Sampled allocation with alignment adds a side channel for profiling information
// in the theap
//----------------------------------------------------------------------------

typedef struct mi_profile_alloc_info_s {
  mi_page_t** ppage;  // the address of the caller's local page variable identifies this allocation even across reentry
  size_t      requested_size;
  size_t      alignment;
  size_t      offset;
} mi_profile_alloc_info_t;

mi_decl_restrict void* _mi_theap_malloc_with_profile_info(mi_theap_t* theap, size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage, size_t requested_size, size_t alignment, size_t offset) {
  #if MI_PROFILE
  mi_theap_t* const original_theap = theap;
  theap = mi_theap_init(theap);
  if mi_unlikely(theap==NULL) {
    if (mi_theap_is_thread_done(original_theap)) { return _mi_theap_malloc_zero(original_theap, size, singleton_align, ppage); }
    errno = ENOMEM;
    return NULL;
  }
  if (!theap->profile_never) {
    mi_assert_internal(ppage != NULL);
    const mi_profile_alloc_info_t info = { ppage, requested_size, alignment, offset };
    const mi_profile_alloc_info_t* const previous = theap->profile_alloc_info;
    theap->profile_alloc_info = &info;
    void* const p = _mi_theap_malloc_zero(theap, size, singleton_align, ppage);
    theap->profile_alloc_info = previous;
    return p;
  }
  #else
  MI_UNUSED(requested_size); MI_UNUSED(alignment); MI_UNUSED(offset);
  #endif
  return _mi_theap_malloc_zero(theap, size, singleton_align, ppage);
}

//----------------------------------------------------------------------------
// Poisson sampling for profiling
//----------------------------------------------------------------------------

// Draws an integer approximating Exp(scale) to give a poisson distribution,
// instead of a fixed period, which avoids sampling bias from allocation
// patterns that happen to align with a constant period
static size_t mi_exp_sample(mi_theap_t* theap, size_t scale) {
  if (scale <= 1) return scale;                                 // keep 0 and 1 as is (to allow sampling every allocation)
  const size_t r  = _mi_theap_random_next(theap) | 1;
  const size_t lz = mi_clz(r);
  // with `r = 2^(MI_SIZE_BITS-1-lz) * m` (for `1 <= m < 2`), we have `-log2(U) = lz + 1 - log2(m)` (for `U = r/2^MI_SIZE_BITS`)
  const size_t frac_q8  = (lz >= MI_SIZE_BITS - 1 ? 0 : (r << (lz + 1)) >> (MI_SIZE_BITS - 8));  // `m-1` in Q8
  const size_t log2m_q8 = frac_q8 + ((frac_q8 * (256 - frac_q8) * 89) >> 16);  // `log2(1+x) ~ x + 0.347*x*(1-x)`
  const size_t bits_q8  = ((lz + 1) << 8) - log2m_q8;  // -log2(U) in Q8
  size_t ln_q8 = (bits_q8 * 45426) >> 16;             // -ln(U) = -log2(U)*ln(2)
  if (ln_q8 > (32 << 8)) { ln_q8 = (32 << 8); }       // clamp the (rare) long tail at 32 times the mean
  size_t next;
  if (mi_mul_overflow(scale >> 8, ln_q8, &next) || next > MI_SAMPLE_RATE_MAX) return MI_SAMPLE_RATE_MAX;
  return next + (((scale & 0xFF) * ln_q8) >> 8) + 1;  // `scale*ln_q8/256`; +1 avoids a zero threshold
}

// randomized (Poisson) with mean `sample_rate` unless `prof->use_fixed_sample_rate`
static size_t mi_profiler_next_sample_rate(mi_theap_t* theap, const mi_profiler_t* prof, size_t sample_rate) {
  return (prof->use_fixed_sample_rate ? sample_rate : mi_exp_sample(theap, sample_rate));
}

//----------------------------------------------------------------------------
// Theap profiler sampling state
//----------------------------------------------------------------------------

// A profiler is active if it is enabled and has an `on_alloc` callback (which is not the case for `mi_nosample_profiler`)
static bool mi_profiler_is_active(const mi_profiler_t* prof) {
  return (prof!=NULL && prof->on_alloc!=NULL && mi_profiler_is_enabled(prof));
}

static mi_profiler_t* mi_heap_profiler_at(const mi_heap_t* heap, size_t i) {
  return mi_atomic_load_ptr_acquire(mi_profiler_t,&heap->profilers[i]);
}

static void mi_theap_profiler_set_sample_rate(mi_theap_t* theap, size_t i, size_t sample_rate) {
  mi_theap_profiler_t* const tp = &theap->profilers[i];
  tp->sample_rate = (sample_rate > MI_SAMPLE_RATE_MAX ? MI_SAMPLE_RATE_MAX : sample_rate);
  _mi_theap_update_sample_rate(theap);
  // The shared countdown is already deducted from the profile countdown.
  const size_t max_countdown = mi_sample_countdown_next(tp->sample_rate, theap->sample_countdown);
  if (tp->sample_countdown > max_countdown) {
    tp->sample_countdown = max_countdown;
  }
}

// Returns the profiler at slot `i` of the theap's heap, and resets the theap sampling state for that slot if the profiler changed.
static mi_profiler_t* mi_theap_profiler_sync(mi_theap_t* theap, size_t i) {
  mi_profiler_t* const prof = mi_heap_profiler_at(mi_theap_heap(theap), i);
  mi_theap_profiler_t* const tp = &theap->profilers[i];
  if (tp->profiler != prof) {
    mi_theap_profiler_set_sample_rate(theap, i, 0);
    tp->profiler = prof;
    tp->reserved = 0;
  }
  return prof;
}

static size_t mi_profiler_initial_sample_rate(const mi_profiler_t* prof) {
  return (prof->initial_sample_rate > 0 ? prof->initial_sample_rate : mi_max(1, mi_option_get_size(mi_option_profile_sample_rate)));
}

// Start (or stop) sampling for each attached profiler that is enabled (or disabled)
void _mi_theap_profilers_check(mi_theap_t* theap) {
  _mi_profiler_auto_check();  // e.g. activate profiling when a USDT tracer attaches
  if (mi_atomic_load_relaxed(&_mi_process.profiler_generation) == 0) return;  // no profiler was ever attached
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_profiler_t* const prof = mi_theap_profiler_sync(theap, i);
    const bool active = mi_profiler_is_active(prof);
    const size_t sample_rate = theap->profilers[i].sample_rate;
    if (active && sample_rate==0) {
      mi_theap_profiler_set_sample_rate(theap, i, mi_profiler_next_sample_rate(theap, prof, mi_profiler_initial_sample_rate(prof)));
    }
    else if (!active && sample_rate!=0) {
      mi_theap_profiler_set_sample_rate(theap, i, 0);
    }
  }
}


//----------------------------------------------------------------------------
// Profile an allocation
//-----------------------------------------------------------------------------

// The header of a profiled block, followed by `count` entries with the sample data for each profiler with an `on_free`, and then the user object
typedef struct mi_profiled_block_s {
  mi_block_t                block;          // `next` is `MI_BLOCK_TAG_PROFILED`
  size_t                    count;          // number of entries
} mi_profiled_block_t;

typedef struct mi_profiled_entry_s {
  size_t                    size;           // byte size of this entry
  size_t                    profiler_state; // the profiler state when sampled; `on_free` is only called if it is still the same generation
  mi_profiler_sample_data_t sample_data;    // (followed by the rest of the user data)
} mi_profiled_entry_t;

static size_t mi_profiled_entry_size(const mi_profiler_t* prof) {
  const size_t user_data_size = (prof->sample_data_size > MI_PROFILE_SAMPLE_DATA_MAX_SIZE ? MI_PROFILE_SAMPLE_DATA_MAX_SIZE : prof->sample_data_size);
  return offsetof(mi_profiled_entry_t, sample_data.user_data) + mi_align_up(user_data_size, sizeof(void*));
}

// call `on_alloc`; allocations made by the profiler itself (e.g. by `backtrace`) are not sampled
static size_t mi_profiler_on_alloc(mi_theap_t* theap, size_t i, mi_profiler_t* prof, mi_profiler_sample_data_t* data, void* p, size_t req_size, uint64_t requested_since_last_sample) {
  mi_tld_t* const tld = mi_theap_tld(theap);
  tld->in_profiler = true;
  const size_t new_sample_rate = (*prof->on_alloc)(prof, data, p, req_size, theap->profilers[i].sample_rate, requested_since_last_sample, mi_theap_heap(theap));
  tld->in_profiler = false;
  return new_sample_rate;
}

// The profiler at index `i` if it is still active (and NULL if stopped or changed, see `_mi_theap_profilers_check`)
static mi_profiler_t* mi_theap_profiler_active_at(mi_theap_t* theap, size_t i) {
  mi_profiler_t* const prof = mi_heap_profiler_at(mi_theap_heap(theap), i);
  return (prof==theap->profilers[i].profiler && mi_profiler_is_active(prof) ? prof : NULL);
}

// Determine the due profilers that are still active (in `profs`, where `requested_since_last_sample[i]!=0`) and return
// how many are due, where `*header_size` is the profile header size for those with an `on_free` (or 0 if none has).
static size_t mi_theap_profilers_due(mi_theap_t* theap, const uint64_t* requested_since_last_sample, mi_profiler_t** profs, size_t* header_size) {
  size_t count = 0;
  *header_size = 0;
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_profiler_t* const prof = (requested_since_last_sample[i]!=0 ? mi_theap_profiler_active_at(theap, i) : NULL);
    profs[i] = prof;
    if (prof!=NULL) {
      count++;
      if (prof->on_free!=NULL) { *header_size = (*header_size==0 ? sizeof(mi_profiled_block_t) : *header_size) + mi_profiled_entry_size(prof); }
    }
  }
  return count;
}

// Set up the sample data entries in the profile header (if `pblock!=NULL`) and call `on_alloc` for each due profiler
static void mi_theap_profiled_init(mi_theap_t* theap, mi_profiled_block_t* pblock, mi_profiler_t** profs, void* p, size_t req_size, const uint64_t* requested_since_last_sample) {
  mi_assert_internal(pblock==NULL || pblock->count==0);
  mi_profiled_entry_t* entry = (pblock==NULL ? NULL : (mi_profiled_entry_t*)(pblock + 1));
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_profiler_t* const prof = profs[i];
    if (prof==NULL) continue;
    mi_profiler_sample_data_t* sample_data = NULL;
    if (prof->on_free!=NULL) {
      mi_assert_internal(entry!=NULL);
      entry->size = mi_profiled_entry_size(prof);
      entry->profiler_state = mi_profiler_state(prof);
      entry->sample_data.user_data_size = entry->size - offsetof(mi_profiled_entry_t, sample_data.user_data);
      sample_data = &entry->sample_data;
      entry = (mi_profiled_entry_t*)((uint8_t*)entry + entry->size);
      pblock->count++;
    }
    const size_t new_sample_rate = mi_profiler_on_alloc(theap, i, prof, sample_data, p, req_size, requested_since_last_sample[i]);
    if (new_sample_rate!=0) {
      mi_theap_profiler_set_sample_rate(theap, i, mi_profiler_next_sample_rate(theap, prof, new_sample_rate));
    }
  }
  mi_theap_stat_counter_increase(theap,profile_samples,1);
}

// Allocate and call `on_alloc` for each due profiler (where `requested_since_last_sample[i]!=0`)
static mi_decl_noinline void* mi_theap_malloc_profiled(mi_theap_t* theap, size_t size, const uint64_t* requested_since_last_sample, mi_singleton_align_t singleton_align, mi_page_t** ppage)
{
  mi_assert_internal(theap!=NULL);
  mi_assert_internal(size>=MI_PADDING_SIZE);
  const size_t req_size = size - MI_PADDING_SIZE;

  // determine the due profilers and the header size for those with an `on_free`
  mi_profiler_t* profs[MI_PROFILERS_MAX];
  size_t header_size = 0;
  if (mi_theap_profilers_due(theap, requested_since_last_sample, profs, &header_size)==0) {
    return _mi_malloc_generic_no_sample(theap,size,singleton_align,ppage);
  }

  void* p;
  mi_profiled_block_t* pblock = NULL;
  if (header_size==0) {
    // just allocate without profiler data (as no profiler has an `on_free`)
    p = _mi_malloc_generic_no_sample(theap,size,singleton_align,ppage);
    if (p==NULL) { return p; }
  }
  else {
    // overallocate a larger block to store the profiler data
    // [MI_BLOCK_TAG_PROFILED] [count] ([size] [profiler state] [ ... profile data ... ])* [... user data ...]
    size_t user_offset = mi_align_up(header_size, MI_MAX_ALIGN_SIZE);
    mi_singleton_align_t block_align = singleton_align;
    if (mi_singleton_alignment(singleton_align) != 0) {
      // Align the user pointer while keeping the underlying singleton block naturally aligned.
      size_t unit = MI_PAGE_OSPAGE_BLOCK_ALIGN2;
      #if MI_CHERI
      // Bound the required alignment using the largest possible prefix (one slice).
      unit = mi_max(unit, mi_bounds_align(mi_bounds_size(_mi_os_good_alloc_size(size + MI_PAGE_ALIGN))));
      #endif
      const size_t offset = mi_singleton_align_offset(singleton_align);
      const size_t block_offset = mi_align_up(offset + header_size, unit);
      if (block_offset > MI_PAGE_ALIGN - mi_page_info_size() || size > MI_MAX_ALLOC_SIZE - (block_offset - offset)) {
        return _mi_malloc_generic_no_sample(theap,size,singleton_align,ppage);
      }
      user_offset = block_offset - offset;
      block_align = mi_singleton_align(mi_singleton_alignment(singleton_align), block_offset,
                                      mi_singleton_align_zero(singleton_align), mi_singleton_align_is_new(singleton_align));
    }
    const size_t oversize    = user_offset + size;
    mi_page_t* page = NULL;
    pblock = (mi_profiled_block_t*)_mi_malloc_generic_no_sample(theap,oversize,block_align,&page);
    if (pblock==NULL) return NULL;
    mi_block_t* const block = &pblock->block;
    mi_assert_internal(page!=NULL);
    if (ppage!=NULL) { *ppage = page; }
    #if MI_PAGE_META_SMALL_IS_ALIGNED
    // we should never allocate something allocated as small in a non-small page or otherwise aligned mi_free_small may fail.
    // (that is why we need to limit the profiler_data_size and `MI_PROFILERS_MAX` as well)
    if (size <= MI_SMALL_SIZE_MAX) { mi_assert_internal(mi_page_can_free_small(page, (uint8_t*)block + user_offset)); }
    #endif

    // Set up the profiled block as an interior pointer so the interior "slow" path is taken on mi_free (where we catch it to call on_free)
    mi_page_set_has_interior_pointers(page, true);
    mi_atomic_store_relaxed(&block->next, MI_BLOCK_TAG_PROFILED);
    pblock->count = 0;
    p = mi_ptr_bounded((uint8_t*)block + user_offset, mi_bounds_user_size(req_size));  // exclude the profile data in front
  }

  mi_assert_internal(mi_singleton_alignment(singleton_align) == 0 ||
                     mi_is_aligned((uint8_t*)p + mi_singleton_align_offset(singleton_align), mi_singleton_alignment(singleton_align)));
  const mi_profile_alloc_info_t* const info = theap->profile_alloc_info;
  const bool has_info = (info != NULL && info->ppage == ppage);
  const size_t user_size = (has_info ? info->requested_size : req_size);
  void* const user_p = (has_info ? mi_ptr_bounded(mi_align_up_ptr_at(p, info->alignment, info->offset), mi_bounds_user_size(user_size)) : p);
  mi_theap_profiled_init(theap, pblock, profs, user_p, user_size, requested_since_last_sample);
  return p;
}

// Is a profile sample due for a profiler with an `on_free` if `req_size` bytes are requested (so the sampled block
// needs a profile header)? Requires `mi_theap_should_sample(theap,req_size)`.
bool _mi_theap_profile_header_is_due(mi_theap_t* theap, size_t req_size) {
  mi_assert_internal(mi_theap_should_sample(theap, req_size));
  if (theap->sample_rate==0 || mi_theap_tld(theap)->in_profiler) return false;
  const uint64_t requested = (uint64_t)(req_size - theap->sample_countdown) + theap->sample_requested;
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    const mi_theap_profiler_t* const tp = &theap->profilers[i];
    if (tp->sample_rate!=0 && requested > tp->sample_countdown) {
      const mi_profiler_t* const prof = mi_theap_profiler_active_at(theap, i);
      if (prof!=NULL && prof->on_free!=NULL) return true;
    }
  }
  return false;
}

// Defer the due profile (and guarded) samples to the next allocation
static void mi_theap_sample_defer(mi_theap_t* theap, const mi_sample_due_t* due) {
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    if (due->profile_requested[i]!=0) { theap->profilers[i].sample_countdown = 0; }
  }
  if (due->guarded_excess > 0) { theap->guarded_sample_countdown = 0; }
}

// Sample a block reallocated in place as a fresh allocation of `req_size` bytes, where `block` is the profiled block
// of `p` (after `_mi_page_profile_on_free`) or NULL if `p` is not profiled. The profile header in front of `p` is
// reused; a due sample that needs a larger header is deferred to the next allocation (as is a due guarded sample).
void _mi_theap_profile_resample(mi_theap_t* theap, mi_block_t* block, void* p, size_t req_size) {
  mi_assert_internal(block==NULL || (mi_block_ptr_is_profiled(block,p) && ((mi_profiled_block_t*)block)->count==0));
  if mi_likely(!mi_theap_should_sample(theap, req_size)) { mi_theap_sample_countdown_sub(theap, req_size); return; }
  if (theap->sample_rate==0) {
    if (!_mi_is_empty_theap(theap)) { theap->sample_countdown = MI_SAMPLE_COUNTDOWN_MAX; }  // as in `mi_theap_malloc_sampled_ex`
    return;
  }
  if (mi_theap_tld(theap)->in_profiler) return;
  mi_sample_due_t due;
  mi_theap_sample_count(theap, req_size, &due);
  if (due.profile_due) {
    mi_profiler_t* profs[MI_PROFILERS_MAX];
    size_t header_size = 0;
    const size_t count = mi_theap_profilers_due(theap, due.profile_requested, profs, &header_size);
    if (header_size > (block==NULL ? 0 : mi_addr(p) - mi_addr(block))) {
      mi_theap_sample_defer(theap, &due);
    }
    else {
      if (count > 0) { mi_theap_profiled_init(theap, (mi_profiled_block_t*)block, profs, p, req_size, due.profile_requested); }
      mi_theap_sample_profiled(theap, &due);
    }
  }
  else if (due.guarded_excess > 0) {
    theap->guarded_sample_countdown = 0;  // retry at the next allocation
  }
  mi_theap_sample_countdown_restart(theap);
}

// Find the profiler attached to the heap with the given generation (with an `on_free`)
static mi_profiler_t* mi_heap_profiler_of_generation(const mi_heap_t* heap, size_t generation) {
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_profiler_t* const prof = mi_heap_profiler_at(heap, i);
    if (prof!=NULL && prof->on_free!=NULL && (mi_profiler_state(prof) >> 1) == generation) { return prof; }
  }
  return NULL;
}

// Count of `_mi_page_profile_on_free` calls in progress: a concurrent free reads the heap of a page that
// `mi_heap_delete` may move to the main heap, so the heap is only freed after this count is zero (see `_mi_profile_frees_wait`).
static _Atomic(size_t) mi_profile_frees_active;

// Mark the thread as running a profiler callback: its allocations are not sampled, and it cannot delete heaps
// (as `_mi_profile_frees_wait` would wait for its own `on_free`). Returns the previous state for `mi_profiler_leave`.
static bool mi_profiler_enter(void) {
  mi_tld_t* const tld = _mi_thread_tld();
  if (tld==NULL) return false;
  const bool in_profiler = tld->in_profiler;
  tld->in_profiler = true;
  return in_profiler;
}

static void mi_profiler_leave(bool in_profiler) {
  mi_tld_t* const tld = _mi_thread_tld();  // reload as the callback may have initialized the thread
  if (tld!=NULL) { tld->in_profiler = in_profiler; }
}

bool _mi_thread_in_profiler(void) {
  const mi_tld_t* const tld = _mi_thread_tld();
  return (tld!=NULL && tld->in_profiler);
}

// Called after all pages of a heap are moved and before the heap is freed.
// The RMW either sees the increment of a concurrent free, or synchronizes with it so that free reads the new heap of the page.
void _mi_profile_frees_wait(void) {
  while (mi_atomic_add_acq_rel(&mi_profile_frees_active, 0) > 0) { _mi_prim_thread_yield(); }
}

void _mi_page_profile_on_free(mi_page_t* page, mi_block_t* block, void* p) {
  mi_assert_internal(mi_block_ptr_is_sampled(block,p));
  mi_profiled_block_t* const pblock = (mi_profiled_block_t*)block;
  mi_atomic_increment_acq_rel(&mi_profile_frees_active);  // before reading the heap (see `_mi_profile_frees_wait`)
  mi_heap_t* const heap = mi_page_heap(page);
  if (heap!=NULL) {
    // only call `on_free` for profilers that sampled the block since they were last attached (even if stopped now)
    // (as the sample data may otherwise refer to deallocated data from a previous profiler)
    const bool in_profiler = mi_profiler_enter();
    mi_profiled_entry_t* entry = (mi_profiled_entry_t*)(pblock + 1);
    for (size_t n = 0; n < pblock->count; n++) {
      mi_profiler_t* const prof = mi_heap_profiler_of_generation(heap, entry->profiler_state >> 1);
      if (prof!=NULL) { (*prof->on_free)(prof, &entry->sample_data, p, heap); }
      entry = (mi_profiled_entry_t*)((uint8_t*)entry + entry->size);
    }
    mi_profiler_leave(in_profiler);
  }
  mi_atomic_decrement_acq_rel(&mi_profile_frees_active);
  pblock->count = 0;  // so `on_free` is called only once (as a block reallocated in place can be sampled again)
}


//----------------------------------------------------------------------------
// Profiling API
//-----------------------------------------------------------------------------*


// Installed in all slots of a heap that is excluded from profiling (see `mi_heap_profile_disable`)
static const mi_profiler_t mi_nosample_profiler = { MI_PROFILE_VERSION, "nosample", NULL, 0, MI_SAMPLE_RATE_MAX, true, NULL, NULL, NULL, NULL, NULL, NULL };

static bool mi_profilers_contain(_Atomic(mi_profiler_t*)* slots, const mi_profiler_t* profiler) {
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    if (mi_atomic_load_ptr_acquire(mi_profiler_t, &slots[i]) == profiler) return true;
  }
  return false;
}

// Add a profiler in the first free slot; fails if it is already present or if there is no free slot.
static bool mi_profilers_add(_Atomic(mi_profiler_t*)* slots, mi_profiler_t* profiler) {
  if (mi_profilers_contain(slots, profiler)) return false;
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_profiler_t* expected = NULL;
    if (mi_atomic_cas_ptr_strong_release(mi_profiler_t, &slots[i], &expected, profiler)) return true;
  }
  return false;
}

static const char* mi_profiler_name(const mi_profiler_t* profiler) {
  return (profiler->name!=NULL ? profiler->name : "unnamed");
}

// Remove a profiler (or all profilers if `profiler==NULL`, except for `mi_nosample_profiler`); returns `true` if any was removed.
static bool mi_profilers_remove(_Atomic(mi_profiler_t*)* slots, mi_profiler_t* profiler, bool verbose) {
  bool removed = false;
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_profiler_t* expected = mi_atomic_load_ptr_acquire(mi_profiler_t, &slots[i]);
    if (expected==NULL || expected==&mi_nosample_profiler || (profiler!=NULL && expected!=profiler)) continue;
    if (mi_atomic_cas_ptr_strong_release(mi_profiler_t, &slots[i], &expected, NULL)) {
      removed = true;
      if (verbose) { _mi_verbose_message("profiler \"%s\" detached\n", mi_profiler_name(expected)); }
    }
  }
  return removed;
}

// Called when a stopped profiler is attached: the fresh generation ensures `on_free` is
// only called for allocations that are sampled by this profiler after it was attached.
static void mi_profiler_new_generation(mi_profiler_t* profiler) {
  const size_t generation = mi_atomic_increment_relaxed(&_mi_process.profiler_generation) + 1;
  mi_atomic_store_release(mi_profiler_pstate(profiler), generation << 1);
}

// A profiler compiled against an incompatible `mimalloc-profile.h` (where the `version` is likely 0) is never attached.
static bool mi_profiler_is_valid(const mi_profiler_t* profiler) {
  return (profiler!=NULL && profiler->version==MI_PROFILE_VERSION);
}

// Attach a profiler to a heap or subprocess; this stops the profiler.
// The new generation must be set before the profiler is published, as otherwise a concurrent free
// could call `on_free` for a block sampled during a previous attachment (with the same generation).
static bool mi_profiler_attach(_Atomic(mi_profiler_t*)* slots, mi_profiler_t* profiler) {
  mi_assert_internal(profiler!=NULL);
  if (!mi_profiler_is_valid(profiler)) {
    _mi_warning_message("cannot attach a profiler with version %zu as mimalloc expects version %d (recompile against the current mimalloc-profile.h)\n", profiler->version, MI_PROFILE_VERSION);
    return false;
  }
  #if !MI_PROFILE
  _mi_warning_message("cannot attach profiler \"%s\" as this build has no profiling support (MI_PROFILE=0)\n", mi_profiler_name(profiler));
  return false;
  #endif
  if (mi_profilers_contain(slots, profiler) || !mi_profilers_contain(slots, NULL)) return false;  // already attached, or no free slot
  mi_profiler_stop(profiler);
  mi_profiler_new_generation(profiler);
  return mi_profilers_add(slots, profiler);
}

mi_decl_export bool mi_heap_profile(mi_heap_t* heap, mi_profiler_t* profiler) {
  if (profiler==NULL) return mi_heap_profile_detach(heap, NULL);
  if (!mi_heap_handle_is_valid(heap)) return false;
  return mi_profiler_attach(heap->profilers, profiler);
}

mi_decl_export bool mi_heap_profile_detach(mi_heap_t* heap, mi_profiler_t* profiler) {
  if (!mi_heap_handle_is_valid(heap)) return false;
  return (mi_profilers_remove(heap->profilers, profiler, false) || profiler==NULL);
}

mi_decl_export void mi_heap_profile_disable(mi_heap_t* heap) {
  if (!mi_heap_handle_is_valid(heap)) return;
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_atomic_store_ptr_release(mi_profiler_t, &heap->profilers[i], (mi_profiler_t*)&mi_nosample_profiler);
  }
}

mi_decl_export bool mi_subproc_profile(mi_subproc_id_t subproc_id, mi_profiler_t* profiler) {
  if (profiler==NULL) return mi_subproc_profile_detach(subproc_id, NULL);
  mi_subproc_t* subproc = _mi_subproc_from_id(subproc_id);
  if (subproc==NULL) return false;
  if (!mi_profiler_attach(subproc->profilers, profiler)) return false;
  _mi_verbose_message("profiler \"%s\" attached\n", mi_profiler_name(profiler));
  mi_lock(&subproc->heaps_lock) {
    for (mi_heap_t* heap = subproc->heaps; heap!=NULL; heap = heap->next) {
      mi_profilers_add(heap->profilers, profiler);
    }
  }
  return true;
}

mi_decl_export bool mi_subproc_profile_detach(mi_subproc_id_t subproc_id, mi_profiler_t* profiler) {
  mi_subproc_t* subproc = _mi_subproc_from_id(subproc_id);
  if (subproc==NULL) return false;
  const bool removed = mi_profilers_remove(subproc->profilers, profiler, true);
  mi_lock(&subproc->heaps_lock) {
    for (mi_heap_t* heap = subproc->heaps; heap!=NULL; heap = heap->next) {
      mi_profilers_remove(heap->profilers, profiler, false);
    }
  }
  return (removed || profiler==NULL);
}

mi_decl_export bool mi_profile(mi_profiler_t* profiler) {
  return mi_subproc_profile(mi_subproc_main(), profiler);
}

mi_decl_export bool mi_profile_detach(mi_profiler_t* profiler) {
  return mi_subproc_profile_detach(mi_subproc_main(), profiler);
}

static bool mi_profiler_is_main(mi_profiler_t* profiler) {
  return mi_profilers_contain(_mi_subproc_main()->profilers, profiler);
}

const char* _mi_profile_auto_disallowed(void) {
  if (MI_SECURE_ENV) return "secure environment mode";
  if (MI_SECURE > 0) return "secure mode";
  if (_mi_os_is_elevated()) return "an elevated process";
  return NULL;
}

// The profiler for auto activation (see `profile/usdt.c`); it is only attached by auto activation
// (such that a profiler that was attached explicitly is never stopped)
mi_profiler_t* _mi_profiler_auto(void) {
  return (mi_profiler_t*)mi_meta_load_maybe(mi_process_get_sealed()->profile_auto_profiler);
}

void _mi_profiler_auto_activate(bool enable) {
  mi_profiler_t* profiler = _mi_profiler_auto();
  if (profiler==NULL || enable == mi_profiler_is_main(profiler)) return;  // already (de)activated
  if (enable && _mi_profile_auto_disallowed() != NULL) return;
  mi_atomic_guard(&_mi_process.profile_auto_guard) {
    profiler = _mi_profiler_auto();  // reload as it may be released concurrently (see `_mi_profiler_auto_done`)
    const bool is_main = (profiler!=NULL && mi_profiler_is_main(profiler));
    if (enable && profiler!=NULL && !is_main) {
      if (mi_profile(profiler)) {  // fails if all profiler slots are taken
        mi_profiler_start(profiler);
      }
    }
    else if (!enable && is_main) {
      mi_profiler_stop(profiler);
      mi_profile_detach(profiler);
    }
  }
}

void _mi_profiler_auto_disable(void) {
  if (!mi_process_get_sealed()->profile_auto_disabled) {
    mi_process_sealed_t* const sealed = _mi_process_unseal();
    sealed->profile_auto_disabled = true;
    _mi_process_seal();
  }
  _mi_profiler_auto_activate(false);
}

mi_profiler_t* _mi_profiler_auto_done(void) {
  mi_profiler_t* const profiler = _mi_profiler_auto();
  if (profiler==NULL) return NULL;
  mi_profiler_t* result = NULL;
  mi_atomic_guard(&_mi_process.profile_auto_guard) {  // if a concurrent (de)activation is in progress, we do not release
    mi_process_sealed_t* const sealed = _mi_process_unseal();
    sealed->profile_auto_profiler = NULL;
    sealed->profile_auto_disabled = true;
    _mi_process_seal();
    if (mi_profiler_is_main(profiler)) {  // still attached: other threads may still use it so we do not release it
      mi_profiler_stop(profiler);
      mi_profile_detach(profiler);
    }
    else {
      result = profiler;
    }
  }
  return result;
}

bool mi_profiler_start(mi_profiler_t* profiler ) {
  if (!mi_profiler_is_valid(profiler)) return false;
  const bool was_running = ((mi_atomic_or_acq_rel(mi_profiler_pstate(profiler), (size_t)1) & 1) != 0);
  if (was_running) return true;
  // for the main heap, if this profiler is attached, start the theap more aggressively
  // otherwise it will be picked up when theaps take the slow generic malloc path (see `_mi_theap_profilers_check`).
  mi_theap_t* const theap = _mi_heap_theap_peek(mi_heap_main());
  if (theap!=NULL && !theap->profile_never) {
    for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
      if (mi_theap_profiler_sync(theap, i)==profiler) { mi_theap_profiler_set_sample_rate(theap, i, 1); }
    }
  }
  return false;
}

bool mi_profiler_stop(mi_profiler_t* profiler) {
  if (!mi_profiler_is_valid(profiler)) return false;
  return ((mi_atomic_and_acq_rel(mi_profiler_pstate(profiler), ~(size_t)1) & 1) != 0);
}

void mi_profiler_snapshot(mi_profiler_t* profiler) {
  if (!mi_profiler_is_valid(profiler)) return;
  if (profiler->on_snapshot==NULL) return;
  mi_atomic_guard(&_mi_process.profile_snapshot_guard) {
    // allocations made by the snapshot are not sampled (issue #1545)
    const bool in_profiler = mi_profiler_enter();
    (*profiler->on_snapshot)(profiler);
    mi_profiler_leave(in_profiler);
  }
}
