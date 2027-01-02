/* ----------------------------------------------------------------------------
Copyright (c) 2019-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

#pragma once
#ifndef MI_ARENA_PAGE_H
#define MI_ARENA_PAGE_H

// Shared by `arena-page.c`, `arena-page-alloc.c`, and `arena-heap.c`

#include "arena.h"

// Guard pages in front of and right after the blocks of a page (see `arena-page-alloc.c:mi_theap_page_guards`)
typedef struct mi_page_guards_s {
  size_t front;   // size of the guard page in front of the blocks (or 0)
  size_t end;     // size of the guard page right after the blocks (or 0)
} mi_page_guards_t;

// The profiler in slot `i` of `heap` if it has an `on_page` callback (or NULL)
static inline mi_profiler_t* mi_heap_page_profiler_at(mi_heap_t* heap, size_t i) {
  mi_profiler_t* const profiler = mi_atomic_load_ptr_acquire(mi_profiler_t, &heap->profilers[i]);
  return (profiler != NULL && profiler->on_page != NULL ? profiler : NULL);
}

static inline bool mi_heap_has_page_profiler(mi_heap_t* heap) {
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    if (mi_heap_page_profiler_at(heap, i) != NULL) return true;
  }
  return false;
}

// Report a page of `size` bytes that is reserved, acquired, or released (`event`) to the page profilers of `heap` in slot order.
// If `can_veto` and a profiler rejects a reservation or acquisition we return `false`; for an acquisition, the profilers
// that accepted it are released again (reservations are not cancelled). Otherwise the return values of the callbacks are ignored.
static inline bool mi_heap_page_notify(mi_on_page_event_t event, bool can_veto, size_t size, size_t block_size, const mi_page_t* page, mi_heap_t* heap) {
  for (size_t i = 0; i < MI_PROFILERS_MAX; i++) {
    mi_profiler_t* const profiler = mi_heap_page_profiler_at(heap, i);
    if (profiler == NULL) continue;
    if (!profiler->on_page(profiler, event, size, block_size, page, heap) && event != MI_ON_PAGE_RELEASE && can_veto) {
      while (event == MI_ON_PAGE_ACQUIRE && i > 0) {
        i--;
        mi_profiler_t* const accepted = mi_heap_page_profiler_at(heap, i);
        if (accepted != NULL) { accepted->on_page(accepted, MI_ON_PAGE_RELEASE, size, block_size, page, heap); }
      }
      return false;
    }
  }
  return true;
}


/* -----------------------------------------------------------
  Arena pages and page meta data
----------------------------------------------------------- */

// Restrict a pointer to page meta data to the page meta data only
static inline mi_page_t* mi_page_meta_bounded(void* p) {
  return (mi_page_t*)mi_ptr_bounded_data(p, sizeof(mi_page_t));
}

static inline mi_arena_pages_t* mi_heap_arena_pages(mi_heap_t* heap, mi_arena_t* arena) {
  mi_assert_internal(arena!=NULL);
  mi_assert_internal(heap!=NULL);
  mi_assert(arena->arena_idx < MI_MAX_ARENAS);
  return mi_atomic_load_ptr_acquire(mi_arena_pages_t, &heap->arena_pages[arena->arena_idx]);
}


// defined in `arena-page.c`
mi_arena_t*       _mi_page_arena_pages(mi_page_t* page, size_t* slice_index, size_t* slice_count, mi_arena_pages_t** parena_pages);
mi_page_t*        mi_arena_page_at_slice(mi_arena_t* arena, size_t slice_index);
mi_page_t*        _mi_arenas_page_try_find_abandoned(mi_theap_t* theap, size_t slice_count, size_t block_size, mi_page_guards_t guards);
mi_arena_pages_t* _mi_heap_ensure_arena_pages(mi_heap_t* heap, mi_arena_t* arena);

// defined in `arena-page-alloc.c`
size_t            _mi_page_full_size(mi_page_t* page);
size_t            _mi_page_notify_size(mi_page_t* page);
void              _mi_arenas_page_free_prim(mi_page_t* page);  // free a page without modifying page_bin stats

#endif
