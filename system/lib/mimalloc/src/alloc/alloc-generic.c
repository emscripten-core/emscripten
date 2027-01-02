/*----------------------------------------------------------------------------
Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

/* -----------------------------------------------------------
  The "slow" allocation path (`mi_malloc_generic`), including
  finding suitable pages with free blocks.
----------------------------------------------------------- */

#include "mimalloc.h"
#include "mimalloc/types.h"
#include "mimalloc/prim/prim-tls.h"
#include "mimalloc/util/stats.h"
#include "mimalloc/alloc/alloc.h"
#include "mimalloc/alloc/free.h"
#include "mimalloc/alloc/page.h"
#include "mimalloc/profile/sample-profile.h"
#include "mimalloc/heap/subproc.h"
#include "mimalloc/heap/process.h"
#include "page-queue.h"
#include "page.h"

// returns `true` if after collection `mi_page_immediate_available` is true.
static inline bool mi_page_free_quick_collect(mi_page_t* page) {
  if mi_likely(page->free != NULL) return true;
  if (page->local_free == NULL) return false;
  // move local_free to free
  #if (MI_SECURE_REUSE_DELAY > 0) || (MI_SECURE_HOLD_BACK > 0)
  if (!_mi_page_local_free_to_free(page)) return false;
  #else
  page->free = page->local_free;
  page->local_free = NULL;
  page->free_is_zero = mi_page_is_zero_on_free(page);
  #endif
  _mi_page_update_sample_countdown(page);
  return true;
}


/* -----------------------------------------------------------
  Find pages with free blocks
-------------------------------------------------------------*/

#define MI_XCOLLECT_SCORE_MAX   (256)  // saturation limit for `xcollect_score`
#define MI_XCOLLECT_SCORE_SHIFT   (5)  // retain bonus = score >> shift  (max 8)
#define MI_XCOLLECT_SCORE_INC     (8)  // a revived page saves a full abandon/reclaim round-trip


// Find a page with free blocks of `page->block_size`.
static mi_decl_noinline mi_page_t* mi_page_queue_find_free_ex(mi_theap_t* theap, mi_page_queue_t* pq, bool first_try)
{
  // search through the pages in "next fit" order
  size_t count = 0;
  long candidate_limit = 0;          // we reset this on the first candidate to limit the search
  long page_full_retain = (pq->block_size > MI_SMALL_MAX_OBJ_SIZE ? 0 : theap->page_full_retain); // only retain small pages
  mi_assert_internal(mi_theap_contains_queue(theap, pq));
  uint16_t* const xcollect_score = &theap->xcollect_score[pq - theap->pages];
  if (page_full_retain >= 0) {
    // adaptively retain more full pages when cross-thread frees keep reviving them (producer/consumer patterns)
    page_full_retain += (long)(*xcollect_score >> MI_XCOLLECT_SCORE_SHIFT);
  }
  mi_page_t* page_candidate = NULL;  // a page with free space
  #if (MI_SECURE_REUSE_DELAY > 0)
  mi_page_t* page_delayed = NULL;    // the first page whose freed blocks are delayed for reuse (used if there are no other candidates)
  size_t delayed_count = 0;
  #endif
  mi_page_t* page = pq->first;
  mi_page_t* const last = pq->last;

  while (page!=NULL)
  {
    mi_page_t* next = page->next; // remember next (as this page can move to another queue)
    count++;
    candidate_limit--;

    // search up to N pages for a best candidate

    // is the local free list non-empty?
    bool immediate_available = mi_page_immediate_available(page);
    if (!immediate_available) {
      // collect freed blocks by us and other threads to we get a proper use count
      const bool collected_xfree = _mi_page_free_collect(page, false);
      immediate_available = mi_page_immediate_available(page);
      if (collected_xfree && immediate_available) {
        // a cross-thread free revived this page: retaining such pages avoids an abandon/reclaim round-trip
        *xcollect_score = (uint16_t)mi_min(*xcollect_score + MI_XCOLLECT_SCORE_INC, MI_XCOLLECT_SCORE_MAX);
      }
      else if (*xcollect_score > 0) {
        (*xcollect_score)--;
      }
    }

    #if (MI_SECURE_REUSE_DELAY > 0)
    if (!immediate_available && page->local_free != NULL && !mi_page_is_expandable(page)) {
      // reuse is delayed: keep the page in the queue (at the back) as a fallback
      if (page_delayed == NULL) { page_delayed = page; }
      if (page_candidate == NULL && ++delayed_count >= MI_SECURE_REUSE_DELAY_PAGES) break;
      if (page!=last && pq->last!=page) { mi_page_queue_move_to_back(theap, pq, page); }
    }
    else
    #endif
    // if the page is completely full, move it to the `mi_pages_full`
    // queue so we don't visit long-lived pages too often.
    if (!immediate_available && !mi_page_is_expandable(page)) {
      page_full_retain--;
      if (page_full_retain < 0) {
        mi_assert_internal(!mi_page_is_in_full(page) && !mi_page_immediate_available(page));
        _mi_page_to_full(page, pq);
      }
      else if (page!=last && pq->last!=page) {
        // avoid revisiting this page for a while
        mi_page_queue_move_to_back(theap, pq, page);
      }
    }
    else {
      // the page has free space, make it a candidate
      // we prefer non-expandable pages with high usage as candidates (to reduce commit, and increase chances of free-ing up pages)
      if (page_candidate == NULL) {
        page_candidate = page;
        candidate_limit = _mi_option_get_fast(mi_option_page_max_candidates);
      }
      else if (mi_page_all_free(page_candidate)) {
        _mi_page_free(page_candidate, pq);
        page_candidate = page;
      }
      // prefer to reuse fuller pages (in the hope the less used page gets freed)
      else if (mi_page_used(page) >= mi_page_used(page_candidate) && !mi_page_is_mostly_used(page)) { // && !mi_page_is_expandable(page)) {
        page_candidate = page;
      }
      // if we find a non-expandable candidate, or searched for N pages, return with the best candidate
      if (immediate_available || candidate_limit <= 0) {
        mi_assert_internal(page_candidate!=NULL);
        break;
      }
    }

  #if 0
    // first-fit algorithm without candidates
    // If the page contains free blocks, we are done
    if (mi_page_immediate_available(page) || mi_page_is_expandable(page)) {
      break;  // pick this one
    }

    // If the page is completely full, move it to the `mi_pages_full`
    // queue so we don't visit long-lived pages too often.
    mi_assert_internal(!mi_page_is_in_full(page) && !mi_page_immediate_available(page));
    _mi_page_to_full(page, pq);
  #endif
    if (page==last) { page=NULL; }  // don't revisit earlier pages that moved to the back
              else  { page = next; }
  } // for each page

  mi_theap_stat_counter_increase(theap, page_searches, count);
  mi_theap_stat_counter_increase(theap, page_searches_count, 1);

  // set the page to the best candidate
  if (page_candidate != NULL) {
    page = page_candidate;
  }
  #if (MI_SECURE_REUSE_DELAY > 0)
  else if (page_delayed != NULL && delayed_count >= MI_SECURE_REUSE_DELAY_PAGES) {
    // too many delayed pages: reuse the first one anyway
    _mi_page_local_free_to_free_now(page_delayed);
    _mi_page_update_sample_countdown(page_delayed);
    page = page_delayed;
  }
  #endif
  if (page != NULL) {
    if (!mi_page_immediate_available(page)) {
      mi_assert_internal(mi_page_is_expandable(page));
      if (!_mi_page_extend_free(theap, page)) {
        page = NULL; // failed to extend
      }
    }
    mi_assert_internal(page == NULL || mi_page_immediate_available(page));
  }

  if (page == NULL) {
    _mi_theap_collect_retired(theap, false); // perhaps make a page available
    if (first_try && !theap->allow_page_abandon && pq->last != NULL && mi_page_immediate_available(pq->last)) {
      // a full page was revived by cross-thread frees and appended to this queue: reuse it before taking a fresh page
      page = mi_page_queue_find_free_ex(theap, pq, false);
      if (page != NULL) return page;
    }
    page = _mi_page_fresh(theap, pq);
    mi_assert_internal(page == NULL || mi_page_immediate_available(page));
    if (page == NULL && first_try) {
      // out-of-memory _or_ an abandoned page with free blocks was reclaimed, try once again
      page = mi_page_queue_find_free_ex(theap, pq, false);
      mi_assert_internal(page == NULL || mi_page_immediate_available(page));
    }
  }
  else {
    mi_assert_internal(page == NULL || mi_page_immediate_available(page));
    // move the page to the front of the queue
    mi_page_queue_move_to_front(theap, pq, page);
    page->retire_expire = 0;
    _mi_page_qsbr_clear(page);
    // _mi_theap_collect_retired(theap, false); // update retire counts; note: increases rss on MemoryLoad bench so don't do this
  }
  mi_assert_internal(page == NULL || mi_page_immediate_available(page));


  return page;
}

// Look for a page with free blocks of `size` but don't try to search or allocate
static inline mi_page_t* mi_page_queue_lookup_free_first(mi_theap_t* theap, mi_page_queue_t* pq) {
  mi_assert_internal(!mi_page_queue_is_singleton(pq));
  mi_page_t* page = pq->first;
  if mi_likely(page!=NULL && mi_page_free_quick_collect(page)) {
    // fast path
    #if MI_SECURE_RANDOM_EXTEND  // in secure mode, we extend half the time to increase randomness (but only if at least half used to limit the working set)
    if (page->capacity < page->reserved && mi_page_used(page) >= page->capacity/2 && ((_mi_theap_random_next(theap) & 1) == 1)) {
      (void)_mi_page_extend_free(theap, page);  // ok if this fails
      mi_assert_internal(mi_page_immediate_available(page));
    }
    #else
    MI_UNUSED(theap);
    #endif
    page->retire_expire = 0;
    _mi_page_qsbr_clear(page);
    mi_assert_internal(mi_page_immediate_available(page));
    mi_assert_internal(mi_is_aligned(mi_page_slice_start(page), MI_PAGE_ALIGN));
    mi_assert_internal(mi_ptr_page(mi_page_start(page))==page);
    return page;
  }
  else {
    return NULL;
  }
}

// Find a page with free blocks of `size`.
static inline mi_page_t* mi_page_queue_find_free(mi_theap_t* theap, mi_page_queue_t* pq) {
  // mi_page_queue_t* pq = mi_page_queue(theap, size);
  mi_assert_internal(!mi_page_queue_is_singleton(pq));

  // check the first page: we even do this with candidate search or otherwise we re-search every time
  mi_page_t* page = mi_page_queue_lookup_free_first(theap,pq);
  if (page==NULL) {
    page = mi_page_queue_find_free_ex(theap, pq, true);
    if (page==NULL) return NULL;
  }
  mi_assert_internal(mi_page_immediate_available(page));
  mi_assert_internal(mi_is_aligned(mi_page_slice_start(page), MI_PAGE_ALIGN));
  mi_assert_internal(mi_ptr_page(mi_page_start(page))==page);
  return page;
}

// Allocate a singleton for a large block, a large alignment, or a reserve, from an arena or the OS.
static mi_page_t* mi_singleton_page_alloc(mi_theap_t* theap, size_t size, mi_singleton_align_t singleton_align, mi_page_queue_t* pq) {
  _mi_theap_qsbr_collect_delayed(theap);
  _mi_theap_collect_singleton_pages(theap);
  const size_t block_size = mi_bounds_size(_mi_os_good_alloc_size(size == 0 ? 1 : size));  // (a reserve can have size 0)
  // on CHERI, very large blocks need a large alignment for exact bounds: use an OS aligned page then (see `mi_page_meta_in_front_block_start`)
  const size_t bounds_align = mi_bounds_align(block_size);
  size_t page_alignment = mi_singleton_alignment(singleton_align);
  if mi_unlikely(bounds_align >= MI_PAGE_MAX_OVERALLOC_ALIGN) {
    page_alignment = mi_max(page_alignment, mi_max(bounds_align, 2*MI_PAGE_MAX_OVERALLOC_ALIGN));
  }
  mi_assert_internal(mi_page_queue_is_singleton(pq));
  mi_page_t* page = _mi_page_fresh_alloc(theap, pq, block_size, page_alignment, singleton_align);
  if (page != NULL) {
    mi_assert_internal(mi_page_block_size(page) >= size);
    mi_assert_internal(mi_page_immediate_available(page));
    mi_assert_internal(mi_page_is_singleton(page));
  }
  return page;
}

// Allocate a page
// Note: in debug mode the size includes MI_PADDING_SIZE and might have overflowed.
static mi_page_t* mi_find_page(mi_theap_t* theap, size_t size, mi_singleton_align_t singleton_align) mi_attr_noexcept {
  const size_t req_size = size - MI_PADDING_SIZE;  // correct for padding_size in case of an overflow on `size`
  if mi_unlikely(req_size > MI_MAX_ALLOC_SIZE) {   // todo: remove as we check in generic_fallback ?
    _mi_error_message(EOVERFLOW, "allocation request is too large (%zu bytes)\n", req_size);
    return NULL;
  }
  mi_page_queue_t* pq = mi_page_queue(theap, (mi_singleton_is_none(singleton_align) ? size : MI_LARGE_MAX_OBJ_SIZE+1));
  mi_page_t* page;
  // singleton allocation?
  if mi_unlikely(mi_page_queue_is_singleton(pq)) {   // || req_size > MI_MAX_ALLOC_SIZE  (checked above)
    page = mi_singleton_page_alloc(theap,size,singleton_align,pq);
  }
  else {
    // otherwise find a page with free blocks in our size segregated queues
    #if MI_PADDING
    mi_assert_internal(size >= MI_PADDING_SIZE);
    #endif
    page = mi_page_queue_find_free(theap,pq);
  }
  if (page==NULL) return NULL;
  mi_assert_internal(mi_page_block_size(page) >= size);
  mi_assert_internal(mi_page_immediate_available(page));
  mi_assert_internal(mi_is_aligned(mi_page_slice_start(page), MI_PAGE_ALIGN));
  mi_assert_internal(mi_ptr_page(mi_page_start(page))==page);
  return page;
}



/* -----------------------------------------------------------
  Users can register a deferred free function called
  when the `free` list is empty. Since the `local_free`
  is separate this is deterministically called after
  a certain number of allocations.
----------------------------------------------------------- */

// The handler and argument are stored in the sealed process data (see `heap/process.h`).
// Not called from within another user callback, nor for detached theaps (as those share a tld and allocate under a lock).
void _mi_deferred_free(mi_theap_t* theap, bool force) {
  theap->heartbeat++;
  const mi_process_sealed_t* const sealed = mi_process_get_sealed();
  if (mi_atomic_load_ptr_relaxed(void,&sealed->deferred_free) == NULL || theap->is_detached) return;
  mi_tld_t* const tld = mi_theap_tld(theap);
  if (tld->recurse==0) {
    tld->recurse++;
    void* arg;
    mi_deferred_free_fun* const fun = (mi_deferred_free_fun*)_mi_process_get_callback(&sealed->deferred_free, &sealed->deferred_arg, &arg);
    if (fun != NULL) { fun(force, theap->heartbeat, arg); }
    tld->recurse--;
  }
}

void mi_register_deferred_free(mi_deferred_free_fun* fn, void* arg) mi_attr_noexcept {
  const mi_process_sealed_t* const sealed = mi_process_get_sealed();
  _mi_process_set_callback(&sealed->deferred_free, &sealed->deferred_arg, (void*)fn, arg);
}


/* -----------------------------------------------------------
  Admin
----------------------------------------------------------- */
static mi_theap_t* mi_malloc_generic_admin(mi_theap_t* theap)
{
  theap = mi_theap_init(theap);
  if (theap==NULL) return NULL;
  mi_assert_internal(mi_theap_is_initialized(theap));

  // do administrative tasks every N generic mallocs
  if mi_unlikely(theap->generic_count >= 1000) {
    theap->generic_collect_count += theap->generic_count;
    theap->generic_count = 0;

    // after a fork, abandon the pages of threads that do not exist in the child (see `heap/subproc.c`)
    _mi_fork_child_try_collect();

    // check if profilers are enabled (unless this theap is permanently excluded, see `mi_theap_profile_never`)
    if (!theap->profile_never) {
      _mi_theap_profilers_check(theap);
    }

    // do a full theap collect every once in a while (10000 by default)
    const long generic_collect = mi_option_get_clamp(mi_option_generic_collect, 1, 1000000L);
    if (theap->generic_collect_count >= generic_collect) {
      theap->generic_collect_count = 0;
      mi_theap_collect(theap, false /* force? */);
    }
    // else if (theap->sample_rate != 0) {             // update stats more aggressively if we are sampling
    //   mi_theap_collect(theap, false /* force? */);  // TODO: make specialized mi_theap_collect_update_stats ?
    // }
    else {
      // otherwise we do a mini-collect
      _mi_deferred_free(theap, false);         // call potential deferred free routines
      _mi_theap_free_batch_collect(theap);
      _mi_theap_collect_retired(theap, false); // free retired pages
    }
  }
  return theap;
}

/* -----------------------------------------------------------
  Generic allocation
----------------------------------------------------------- */

static bool mi_malloc_generic_check_size(size_t size) {
  const size_t req_size = size - MI_PADDING_SIZE;
  if mi_unlikely(req_size > MI_MAX_ALLOC_SIZE - MI_PADDING_SIZE) {
    _mi_error_message(EOVERFLOW, "allocation request is too large (%zu bytes)\n", req_size);
    return false;
  }
  return true;
}

// Allocate from a page of the right size (without sampling)
static mi_decl_func_align void* mi_malloc_generic_from_page(mi_theap_t* theap, size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage)
{
  // find (or allocate) a page of the right size
  mi_page_t* page = mi_find_page(theap, size, singleton_align);
  if mi_unlikely(page == NULL) { // first time out of memory, try to collect and retry the allocation once more
    mi_theap_collect(theap, true /* force? */);
    page = mi_find_page(theap, size, singleton_align);
  }

  if mi_unlikely(page == NULL) { // out of memory
    _mi_error_message(ENOMEM, "unable to allocate memory (%zu bytes)\n", size - MI_PADDING_SIZE);
    return NULL;
  }

  mi_assert_internal(mi_page_immediate_available(page));
  mi_assert_internal(mi_page_block_size(page) >= size);
  mi_assert_internal(mi_is_aligned(mi_page_slice_start(page), MI_PAGE_ALIGN));
  mi_assert_internal(mi_ptr_page(mi_page_start(page))==page);

  // and try again, this time succeeding! (i.e. this should never recurse through _mi_page_malloc_zero)
  if (ppage!=NULL) { *ppage = page; }
  void* const p = _mi_page_malloc_zero(theap,page,size,mi_singleton_align_zero(singleton_align));
  mi_assert_internal(p != NULL);
  _mi_page_update_sample_countdown(page);

  // Leave ordinary small pages in their size queue for the next search.
  if (mi_page_is_full(page) && !mi_page_is_small(page)) {
    _mi_page_to_full(page, mi_page_queue_of(page));
  }
  return p;
}

// Allocate on a thread after `mi_thread_done` (for example in thread-local destructors)
// using the detached theap (instead of re-initializing the thread which could leak).
// Note: `size` includes `MI_PADDING_SIZE`.
static mi_decl_noinline void* mi_malloc_generic_thread_done(size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage)
{
  return _mi_detached_malloc(_mi_subproc(), size - MI_PADDING_SIZE, singleton_align, ppage);
}

static inline void* mi_malloc_generic_fallback_ex(mi_theap_t* original_theap, size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage)
{
  mi_theap_t* const theap = mi_malloc_generic_admin(original_theap);
  if mi_unlikely(theap==NULL) {
    return (mi_theap_is_thread_done(original_theap) ? mi_malloc_generic_thread_done(size, singleton_align, ppage) : NULL);
  }

  // check allocation size
  if (!mi_malloc_generic_check_size(size)) return NULL;

  if mi_unlikely(mi_theap_should_sample(theap, size - MI_PADDING_SIZE)) {
    if (theap->sample_rate!=0) { return _mi_theap_malloc_sampled(theap, size - MI_PADDING_SIZE, singleton_align, ppage); }
    theap->sample_countdown = MI_SAMPLE_COUNTDOWN_MAX;
  }
  return mi_malloc_generic_from_page(theap, size, singleton_align, ppage);
}

// Every failing allocation that reaches the generic path ends here (or in `_mi_theap_malloc_sampled`).
// We always set `errno` to `ENOMEM` (as required by POSIX), independent of the error code passed to
// the error handler (which may be more specific, like `EOVERFLOW`).
static mi_decl_func_align mi_decl_noinline void* mi_malloc_generic_fallback(mi_theap_t* theap, size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage)
{
  void* const p = mi_malloc_generic_fallback_ex(theap, size, singleton_align, ppage);
  if mi_unlikely(p==NULL) { errno = ENOMEM; }
  return p;
}


// Generic allocation routine if the fast path (`alloc/alloc.c:mi_page_malloc`) does not succeed.
// Note: in debug mode the size includes MI_PADDING_SIZE and might have overflowed.
mi_decl_func_align mi_decl_restrict void* _mi_malloc_generic(mi_theap_t* theap, size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage) mi_attr_noexcept
{
  #if !MI_THEAP_INITASNULL
  mi_assert_internal(theap != NULL);
  #endif
  mi_assert_internal(mi_singleton_alignment(singleton_align) == 0 || mi_singleton_alignment(singleton_align) > MI_PAGE_MAX_OVERALLOC_ALIGN);
  mi_page_t* page = NULL;

  // fast path objects that fit in a small page
  if mi_likely(mi_theap_is_initialized(theap) && mi_theap_has_valid_cookie(theap) && ++theap->generic_count < 1000 && mi_singleton_is_none(singleton_align)) {  // invalid handles are reported in the fallback
    const size_t req_size = size - MI_PADDING_SIZE;  // correct for padding_size in case of an overflow on `size`
    if (req_size < MI_SMALL_MAX_OBJ_SIZE)
    {
      #if MI_SAMPLE
      if mi_likely(!mi_theap_should_sample(theap,req_size)) // ensure we don't need to take a sample
      #endif
      {
        mi_page_queue_t* pq = mi_page_queue(theap, size);
        mi_assert_internal(pq!=NULL && !mi_page_queue_is_singleton(pq));
        page = mi_page_queue_find_free(theap,pq);
        // mi_assert_internal(mi_page_block_size(page) <= MI_SMALL_MAX_OBJ_SIZE);
        if (page!=NULL) {
          if (ppage!=NULL) { *ppage = page; }
          mi_assert_internal(mi_page_immediate_available(page)); // we should never recurse in _mi_page_malloc_zero
          void* p = _mi_page_malloc_zero(theap,page,size,mi_singleton_align_zero(singleton_align));  // always succeeds
          mi_assert_internal(p != NULL);
          return p;
        }
      }
    }
  }
  // otherwise fallback
  return mi_malloc_generic_fallback(theap,size,singleton_align,ppage);
}

// Generic allocation without sampling
mi_decl_restrict void* _mi_malloc_generic_no_sample(mi_theap_t* original_theap, size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage) mi_attr_noexcept
{
  // do the admin first as it can update the sample rate; we never call it (or the sampling path) recursively here
  mi_theap_t* const theap = mi_malloc_generic_admin(original_theap);
  if mi_unlikely(theap==NULL) {
    return (mi_theap_is_thread_done(original_theap) ? mi_malloc_generic_thread_done(size, singleton_align, ppage) : NULL);
  }
  if (!mi_malloc_generic_check_size(size)) return NULL;
  const size_t sample_countdown = theap->sample_countdown;
  theap->sample_countdown = MI_SAMPLE_COUNTDOWN_MAX;  // don't count this allocation
  mi_page_t* page = NULL;
  void* p = mi_malloc_generic_from_page(theap, size, singleton_align, &page);
  if (ppage!=NULL) { *ppage = page; }
  // other allocations can be counted in batches during this allocation as well
  const size_t counted = MI_SAMPLE_COUNTDOWN_MAX - theap->sample_countdown;
  #if MI_SAMPLE==1
  const size_t self = (p==NULL ? 0 : mi_page_usable_block_size(page));  // as counted by `mi_theap_adjust_sample_countdown`
  #else
  const size_t self = (p==NULL ? 0 : size - MI_PADDING_SIZE);
  #endif
  // the sample rate may have changed (e.g. by a profiler `on_free` callback during a collect)
  theap->sample_countdown = (theap->sample_rate!=0 && sample_countdown > theap->sample_rate ? theap->sample_rate : sample_countdown);
  if (counted > self) { mi_theap_sample_countdown_sub(theap, counted - self); }
  return p;
}
