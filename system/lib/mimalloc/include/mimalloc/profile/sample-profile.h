/* ----------------------------------------------------------------------------
Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/
#pragma once
#ifndef MI_PROFILE_SAMPLE_PROFILE_H
#define MI_PROFILE_SAMPLE_PROFILE_H

#include "../types.h"
#include "../util/libc.h"   // _mi_memzero_var

mi_decl_restrict void* _mi_theap_malloc_sampled(mi_theap_t* theap, size_t req_size, mi_singleton_align_t singleton_align, mi_page_t** ppage) mi_attr_noexcept;
mi_decl_restrict void* _mi_theap_malloc_with_profile_info(mi_theap_t* theap, size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage, size_t requested_size, size_t alignment, size_t offset);
size_t        _mi_theap_update_sample_rate(mi_theap_t* theap);
void          _mi_theap_profilers_check(mi_theap_t* theap);  // called periodically from the generic malloc to start (or stop) sampling for the attached profilers

void          _mi_page_profile_on_free(mi_page_t* page, mi_block_t* block, void* p);
void          _mi_profile_frees_wait(void);  // wait until no concurrent `_mi_page_profile_on_free` can access a heap whose pages were moved
bool          _mi_thread_in_profiler(void);  // true while the current thread runs a profiler callback
bool          _mi_theap_profile_header_is_due(mi_theap_t* theap, size_t req_size);                     // is a profile sample due that needs a profile header
void          _mi_theap_profile_resample(mi_theap_t* theap, mi_block_t* block, void* p, size_t req_size);  // sample a block reallocated in place (with `block` its profiled block or NULL)

const char*   _mi_profile_auto_disallowed(void);  // Returns the reason why automatic profiling is not allowed (in secure mode or elevated processes), or NULL if allowed
mi_profiler_t* _mi_profiler_auto(void);           // The profiler for auto activation (or NULL), see `mi_process_sealed_t.profile_auto_profiler`
void          _mi_profiler_auto_activate(bool enable);  // Attach and start (or stop and detach) the auto profiler on the main sub-process (if not already in that state and allowed)
void          _mi_profiler_auto_disable(void);    // Permanently disable auto activation (and end an auto activated session)
mi_profiler_t* _mi_profiler_auto_done(void);      // Disable auto activation and clear the auto profiler; returns it if it can be released (if it was not attached)
void          _mi_profiler_auto_check(void);      // Called periodically from the generic malloc to automatically (de)activate a profiler, e.g. when a USDT tracer attaches (see `profile/usdt.c`)
void          _mi_usdt_profiler_done(void);       // Called at process termination to release the auto USDT profiler (see `profile/usdt.c`)

// permanently exclude a theap from profiling (mirrors `mi_heap_profile_disable` but at the theap level);
// used for detached/meta theaps used to bootstrap thread/theap metadata, since sampling those can call
// back into the profiler while allocating on a not yet (re-)initialized thread, causing deadlock.
static inline void mi_theap_profile_never(mi_theap_t* theap) {
  theap->profile_never = true;
  _mi_memzero_var(theap->profilers);
}

/* -------------------------------------------------------------------
  Guarded and profiled objects
------------------------------------------------------------------- */

#define MI_SAMPLE_RATE_MAX        (SIZE_MAX/4)
#define MI_SAMPLE_COUNTDOWN_MAX   (MI_MAX_ALLOC_SIZE)

static inline bool mi_theap_should_sample(mi_theap_t* theap, size_t req_size) {
  // note: this should return `true` on an empty theap so we initialize it's countdown to `-1`.
  mi_assert_internal(req_size <= SIZE_MAX/2);
  // const size_t sample_countdown = theap->sample_countdown - req_size;
  // return ((mi_ssize_t)sample_countdown < 0);
  return ((mi_ssize_t)theap->sample_countdown < (mi_ssize_t)req_size);
}

// count requested bytes against the sample countdown (where any bytes beyond the countdown are added to `sample_requested`)
static inline void mi_theap_sample_countdown_sub(mi_theap_t* theap, uint64_t requested) {
  if (requested <= theap->sample_countdown) {
    theap->sample_countdown -= (size_t)requested;
  }
  else {
    theap->sample_requested += requested - theap->sample_countdown;
    theap->sample_countdown = 0;
  }
}

// we always align guarded pointers in a block at an offset
// the block `next` field is then used as a tag to distinguish regular offset aligned blocks from guarded ones
#define MI_BLOCK_TAG_ALIGNED   ((mi_encoded_t)(0))
#define MI_BLOCK_TAG_PROFILED  ((mi_encoded_t)(1))
#define MI_BLOCK_TAG_GUARDED   (~MI_BLOCK_TAG_ALIGNED)

static inline bool mi_block_ptr_is_sampled(const mi_block_t* block, const void* p) {
  #if MI_GUARDED || MI_PROFILE
    const ptrdiff_t offset = (uint8_t*)p - (uint8_t*)block;
    return (offset >= (ptrdiff_t)(sizeof(mi_block_t)) && mi_atomic_load_relaxed(&block->next) != MI_BLOCK_TAG_ALIGNED);
  #else
    MI_UNUSED(block); MI_UNUSED(p);
    return false;
  #endif
}

static inline bool mi_block_ptr_has_sample_tag(const mi_block_t* block, const void* p, mi_encoded_t tag) {
  #if MI_GUARDED || MI_PROFILE
    const ptrdiff_t offset = (uint8_t*)p - (uint8_t*)block;
    return (offset >= (ptrdiff_t)(sizeof(mi_block_t)) && mi_atomic_load_relaxed(&block->next) == tag);
  #else
    MI_UNUSED(block); MI_UNUSED(p);
    return false;
  #endif
}

static inline bool mi_block_ptr_is_profiled(const mi_block_t* block, const void* p) {
  return mi_block_ptr_has_sample_tag(block, p, MI_BLOCK_TAG_PROFILED);
}

static inline bool mi_block_ptr_is_guarded(const mi_block_t* block, const void* p) {
  return mi_block_ptr_has_sample_tag(block, p, MI_BLOCK_TAG_GUARDED);
}

// The profiler state is stored in its `reserved` field as `(generation << 1) | enabled`,
// where the profiler gets a fresh generation each time it is attached.
static inline _Atomic(size_t)* mi_profiler_pstate(const mi_profiler_t* prof) {
  return (_Atomic(size_t)*)&prof->reserved;
}

static inline size_t mi_profiler_state(const mi_profiler_t* prof) {
  return mi_atomic_load_acquire(mi_profiler_pstate(prof));
}

static inline bool mi_profiler_is_enabled(const mi_profiler_t* prof) {
  return ((mi_profiler_state(prof) & 1) != 0);
}

// The `reserved` field of the theap sampling state for a profiler (for builtin profilers to avoid thread locals)
static inline uintptr_t* mi_theap_profiler_reserved(mi_theap_t* theap, const mi_profiler_t* prof) {
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    if (theap->profilers[i].profiler == prof) { return &theap->profilers[i].reserved; }
  }
  return NULL;
}

#endif
