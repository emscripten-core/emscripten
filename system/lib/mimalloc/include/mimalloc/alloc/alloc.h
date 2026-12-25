/* ----------------------------------------------------------------------------
Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/
#pragma once
#ifndef MI_ALLOC_ALLOC_H
#define MI_ALLOC_ALLOC_H

#include "../types.h"
#include "../util/libc.h"
#include "../util/options.h"
#include "page.h"     // mi_page_is_small
#include "../heap/theap.h"

// Singleton alignment and in-block offset, or a singleton reserve size and optional block start hint (all zero for ordinary
// allocation), with reserve:1, new:1 (or start:1 with a reserve) and zero:1 in the low bits. (Encoded like this to avoid stack frames with msvc x64)
struct mi_singleton_align_s {
  size_t aligned_with_offset;
};


mi_decl_restrict void* _mi_page_malloc_zero(mi_theap_t* theap, mi_page_t* page, size_t size, bool zero) mi_attr_noexcept;                  // called from `_mi_theap_malloc_aligned`
bool                   _mi_page_singleton_can_shrink(const mi_page_t* page, size_t size, size_t newsize);
void                   _mi_page_reset_tail(const mi_page_t* page, void* p, size_t newsize, size_t usable);
void*                  _mi_page_try_grow_in_place(mi_theap_t* theap, mi_page_t* page, void* p, size_t size, size_t oldsize, size_t newsize, bool zero, bool keep_tag);
mi_block_t*            _mi_page_profiled_block(const mi_page_t* page, const void* p);
void                   _mi_page_realloc_resample(mi_theap_t* theap, mi_page_t* page, mi_block_t* pblock, void* p, size_t newsize);
mi_decl_restrict void* _mi_theap_malloc_zero(mi_theap_t* theap, size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage) mi_attr_noexcept;     // called from `_mi_theap_malloc_aligned`
void*                  _mi_theap_realloc_zero(mi_theap_t* theap, void* p, size_t oldsize, size_t newsize, bool zero) mi_attr_noexcept;
bool                   _mi_realloc_check_same_heap_slow(mi_theap_t* theap, const mi_heap_t* heap, const void* p);
mi_singleton_align_t   _mi_realloc_copy_align(const mi_page_t* page, size_t size, size_t newsize);
void                   _mi_realloc_copy(mi_page_t* newpage, void* newp, const mi_page_t* page, void* p, size_t size);
void                   _mi_error_count_size_overflow(size_t count, size_t size);   // sets `errno` to `ENOMEM`

// Safe multiply `count*size` into `total`; return `true` on overflow (and set `errno` to `ENOMEM` as required by POSIX).
// Saturating multiply `count*size` (returns `SIZE_MAX` on overflow).
static inline size_t mi_count_size_saturate(size_t count, size_t size) {
  size_t total;
  return (mi_mul_overflow(count, size, &total) ? SIZE_MAX : total);
}

static inline bool mi_count_size_overflow(size_t count, size_t size, size_t* total) {
  if (count==1) {  // quick check for the case where count is one (common for C++ allocators)
    *total = size;
    return false;
  }
  else if mi_likely(!mi_mul_overflow(count, size, total)) {
    return false;
  }
  else {
    *total = SIZE_MAX;
    _mi_error_count_size_overflow(count, size);
    return true;
  }
}

// A realloc must stay in the original heap, whether it moves or not (issue #1537).
static inline bool mi_realloc_check_same_heap(mi_theap_t* theap, const mi_page_t* page, const void* p) {
  const mi_heap_t* const heap = mi_page_heap(page);
  if mi_likely(theap != NULL && mi_theap_heap_peek(theap) == heap) return true;
  return _mi_realloc_check_same_heap_slow(theap,heap,p);
}

// Can a reallocation to `newsize` keep a block `p` of `size` usable bytes in `page` in place?
// Only if it fits with at most 12.5% waste, or if it is in a singleton that can shrink (see `_mi_page_singleton_can_shrink`).
#ifndef MI_REALLOC_SHRINK_FACTOR
#define MI_REALLOC_SHRINK_FACTOR 8     // size - (size/MI_REALLOC_SHRINK_FACTOR) is the maximum allowed waste when shrinking
#endif
static inline bool mi_realloc_can_shrink_in_place(const mi_page_t* page, const void* p, size_t size, size_t newsize) {
  if mi_likely(newsize > size) return false;                                                    // grow
  if mi_unlikely(!mi_page_can_free_sized(page,p,newsize)) return false;                         // keep `mi_free_sized(p,newsize)` valid
  if mi_likely(newsize >= size - (size/MI_REALLOC_SHRINK_FACTOR)) return true;                  // not too much waste
  return (mi_page_is_singleton(page) && _mi_page_singleton_can_shrink(page, size, newsize));
}

// If a singleton is reallocated to a smaller size, potentially reset memory in the unused tail.
static inline void mi_page_try_reset_tail(const mi_page_t* page, void* p, size_t newsize, size_t usable) {
  if mi_unlikely(newsize < usable && mi_page_is_singleton(page)) { _mi_page_reset_tail(page, p, newsize, usable); }
}

// The profiled block of `p` (or NULL if `p` is not profiled). Profiled blocks are always in pages with interior pointers.
static inline mi_block_t* mi_page_profiled_block(const mi_page_t* page, const void* p) {
  #if MI_SAMPLE
  if mi_likely(!mi_page_has_interior_pointers(page)) return NULL;
  return _mi_page_profiled_block(page, p);
  #else
  MI_UNUSED(page); MI_UNUSED(p);
  return NULL;
  #endif
}

static inline bool mi_page_is_profiled(const mi_page_t* page, const void* p) {
  return (mi_page_profiled_block(page, p) != NULL);
}

// For sampling, a reallocation is a free followed by an allocation of the new size. Therefore, a profiled block is
// reallocated afresh, except for huge blocks that are sampled again in place (to avoid a large copy).
// An unprofiled block that shrinks in place is not sampled (as no new bytes are allocated).
static inline bool mi_realloc_can_stay_in_place(const mi_page_t* page, const void* p, size_t size) {
  return (!mi_page_is_profiled(page, p) || size > MI_LARGE_MAX_OBJ_SIZE);
}

// Sample `p` again with `newsize` bytes if it is profiled (and stays in place).
static mi_decl_forceinline void mi_realloc_resample_in_place(mi_theap_t* theap, mi_page_t* page, void* p, size_t newsize) {
  mi_block_t* const pblock = mi_page_profiled_block(page, p);
  if mi_unlikely(pblock != NULL) { _mi_page_realloc_resample(theap, page, pblock, p, newsize); }
}

// Try to grow a block `p` of `size` usable bytes in `page` (or NULL) in place to `newsize` (and zero from `oldsize` if `zero`).
// Only blocks in a singleton page (huge or over-aligned) that is abandoned or owned by this thread can grow in place.
// Returns `p` (possibly with another memory tag unless `keep_tag`) or NULL if it cannot grow in place.
static inline void* mi_realloc_try_grow_in_place(mi_theap_t* theap, mi_page_t* page, void* p, size_t size, size_t oldsize, size_t newsize, bool zero, bool keep_tag) {
  if mi_likely(newsize <= size || page == NULL || !mi_page_is_singleton(page)) return NULL;
  return _mi_page_try_grow_in_place(theap, page, p, size, oldsize, newsize, zero, keep_tag);
}

// ---------------------------------------------------------------------------
// Singleton alignment
// ---------------------------------------------------------------------------

#define MI_SINGLETON_ZERO     ((size_t)1)
#define MI_SINGLETON_NEW      ((size_t)2)
#define MI_SINGLETON_START    ((size_t)2)   // shares the new bit as a reserve is never for `new`
#define MI_SINGLETON_RESERVE  ((size_t)4)
#define MI_SINGLETON_FLAGS    ((size_t)7)
#if MI_MAX_ALIGN_SIZE < 8
#error "the singleton offset must leave room for the flag bits"
#endif

static inline mi_singleton_align_t mi_singleton_align(size_t alignment, size_t offset, bool zero, bool is_new) {
  mi_assert_internal(alignment == 0 ? offset == 0 : (mi_is_power_of_two(alignment) && alignment > MI_PAGE_MAX_OVERALLOC_ALIGN));
  mi_assert_internal(offset <= MI_PAGE_ALIGN - mi_page_info_size());
  mi_assert_internal(offset % MI_MAX_ALIGN_SIZE == 0);
  const mi_singleton_align_t align = { alignment | offset | (is_new ? MI_SINGLETON_NEW : 0) | (zero ? MI_SINGLETON_ZERO : 0) };
  return align;
}

static inline mi_singleton_align_t mi_singleton_align_none(bool zero, bool is_new) {
  return mi_singleton_align(0, 0, zero, is_new);
}

// A singleton in OS memory that reserves `reserve` bytes (a multiple of the slice size) so it can grow in place,
// preferably with its block at `start_hint` bytes from the start of its slices (if below `MI_ARENA_SLICE_SIZE`).
static inline mi_singleton_align_t mi_singleton_reserve(size_t reserve, size_t start_hint, bool zero) {
  mi_assert_internal(reserve > 0 && reserve % MI_ARENA_SLICE_SIZE == 0);
  const size_t start = (start_hint < MI_ARENA_SLICE_SIZE && start_hint % MI_MAX_ALIGN_SIZE == 0 ? start_hint | MI_SINGLETON_START : 0);
  const mi_singleton_align_t align = { reserve | start | MI_SINGLETON_RESERVE | (zero ? MI_SINGLETON_ZERO : 0) };
  return align;
}

static inline size_t mi_singleton_alignment(mi_singleton_align_t align) {
  return ((align.aligned_with_offset & MI_SINGLETON_RESERVE) != 0 ? 0 : (align.aligned_with_offset & ~(MI_ARENA_SLICE_SIZE - 1)));
}

static inline size_t mi_singleton_reserve_size(mi_singleton_align_t align) {
  return ((align.aligned_with_offset & MI_SINGLETON_RESERVE) == 0 ? 0 : (align.aligned_with_offset & ~(MI_ARENA_SLICE_SIZE - 1)));
}

// No alignment, offset, or reserve?
static inline bool mi_singleton_is_none(mi_singleton_align_t align) {
  return ((align.aligned_with_offset & ~(MI_SINGLETON_NEW | MI_SINGLETON_ZERO)) == 0);
}

// The in-block offset of an alignment (only valid with a `mi_singleton_alignment`).
static inline size_t mi_singleton_align_offset(mi_singleton_align_t align) {
  return (align.aligned_with_offset & (MI_ARENA_SLICE_SIZE - 1) & ~MI_SINGLETON_FLAGS);
}

// The preferred block start of a reserve (or `MI_ARENA_SLICE_SIZE` if there is none).
static inline size_t mi_singleton_start_hint(mi_singleton_align_t align) {
  const size_t start = MI_SINGLETON_RESERVE | MI_SINGLETON_START;
  return ((align.aligned_with_offset & start) != start ? MI_ARENA_SLICE_SIZE : mi_singleton_align_offset(align));
}

static inline bool mi_singleton_align_zero(mi_singleton_align_t align) {
  return ((align.aligned_with_offset & MI_SINGLETON_ZERO) != 0);
}

static inline bool mi_singleton_align_is_new(mi_singleton_align_t align) {
  return ((align.aligned_with_offset & (MI_SINGLETON_RESERVE | MI_SINGLETON_NEW)) == MI_SINGLETON_NEW);
}

#endif
