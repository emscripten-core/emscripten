/* ----------------------------------------------------------------------------
Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

#include "mimalloc.h"
#include "mimalloc/prim/prim-tls.h"
#include "mimalloc/prim/prim-mte.h"  // mi_ptr_memtag_meta
#include "mimalloc/util/stats.h"
#include "mimalloc/util/memid.h"
#include "mimalloc/arena/arena-alloc.h"
#include "mimalloc/arena/arena.h"
#include "mimalloc/heap/page-map.h"
#include "mimalloc/profile/sample-profile.h"
#include "mimalloc/heap/subproc.h"
#include "mimalloc/heap/process.h"
#include "mimalloc/alloc/page.h"
#include "mimalloc/alloc/alloc.h"  // _mi_theap_malloc_zero
#include "mimalloc/heap/theap.h"   // _mi_theap_create
#include "mimalloc/util/threadlocal.h"
#include "mimalloc/alloc/free.h"

// the list of sub-processes is in the sealed `subprocs` (and the main subprocess is allocated in the process meta data)

/* -----------------------------------------------------------
  Meta-data allocation
  We allocate thread local data and theaps through a dedicated
  theap `subproc.theap_meta` which uses a detached tld with
  a detached thread id. The initial theap_meta is statically
  allocated and can thus be used to allocate on an as yet
  uninitialized thread or process.
  We need to take a lock though to allocate safely on the
  detached `theap_meta`.
----------------------------------------------------------- */

// Only allocate under the meta lock; zeroing is done outside it to reduce contention.
static void* mi_meta_alloc_ex( mi_subproc_t* subproc, size_t size, size_t alignment, bool zero, mi_memid_t* memid ) {
  mi_assert_internal(subproc->theap_meta != NULL);
  void* p = NULL;
  mi_lock(&subproc->theap_meta_lock) {
    p = (alignment==0 ? mi_theap_malloc(subproc->theap_meta, size) : mi_theap_malloc_aligned(subproc->theap_meta, size, alignment));
  }
  if (p!=NULL && zero) { mi_memzero(p, size); } // zero outside the lock
  if (memid != NULL) { *memid = (p==NULL ? _mi_memid_none() : _mi_memid_create_malloc(p,size,zero) ); }
  return p;
}

void* _mi_meta_malloc( mi_subproc_t* subproc, size_t size, mi_memid_t* memid ) {
  return mi_meta_alloc_ex(subproc, size, 0, false, memid);
}

void* _mi_meta_zalloc( mi_subproc_t* subproc, size_t size, mi_memid_t* memid ) {
  return mi_meta_alloc_ex(subproc, size, 0, true, memid);
}

void* _mi_meta_zalloc_aligned( mi_subproc_t* subproc, size_t size, size_t aligned, mi_memid_t* memid ) {
  return mi_meta_alloc_ex(subproc, size, aligned, true, memid);
}

void* _mi_meta_rezalloc( mi_subproc_t* subproc, void* oldp, size_t newsize, mi_memid_t* memid ) {
  // note: the copy and `mi_free` of the old block are done outside the meta lock.
  void* p = mi_meta_alloc_ex(subproc, newsize, 0, true, NULL);
  if (p!=NULL) {
    if (oldp!=NULL) {
      const size_t oldsize  = mi_usable_size(oldp);
      const size_t copysize = (newsize < oldsize ? newsize : oldsize);
      mi_memcpy(p,oldp,copysize);
      if (memid!=NULL) { _mi_meta_free(subproc,oldp,*memid); }
                  else { mi_free(oldp); }
    }
    if (memid!=NULL) { *memid = _mi_memid_create_malloc(p,newsize,true); }
  }
  else {
    if (memid!=NULL) { *memid = _mi_memid_none(); }
  }
  return p;
}

void _mi_meta_free(mi_subproc_t* subproc, void* p, mi_memid_t memid) {
  if (p==NULL || mi_memid_needs_no_free(memid)) return;
  if (memid.memkind == MI_MEM_MALLOC) {
    mi_free(p);
  }
  else {
    mi_assert_internal(subproc!=NULL);
    _mi_arenas_free(subproc, p, _mi_memid_size(memid), memid);
  }
}

bool _mi_meta_is_meta_page(const mi_subproc_t* subproc, const mi_page_t* page) {
  if (page==NULL) return false;
  mi_theap_t* theap = page->theap;
  return (theap != NULL && theap == subproc->theap_meta);
}


/* -----------------------------------------------------------
  Detached allocation
  User allocations without a live thread (for example after
  `mi_thread_done`) use a dedicated detached theap
  `subproc.theap_detached` so user data is never mixed with meta-data.
  It is created on demand, uses the detached tld of `theap_meta`,
  and needs a lock to allocate safely.
----------------------------------------------------------- */

// called with the `theap_detached_lock` held
static mi_theap_t* mi_subproc_theap_detached_get_or_init(mi_subproc_t* subproc) {
  if (subproc->theap_detached == NULL) {
    mi_theap_t* const theap = _mi_theap_create(_mi_subproc_heap_main(subproc), mi_theap_tld(subproc->theap_meta));
    if (theap != NULL) { mi_theap_profile_never(theap); }  // profiler callbacks could re-enter under the lock
    subproc->theap_detached = theap;
  }
  return subproc->theap_detached;
}

void* _mi_detached_malloc(mi_subproc_t* subproc, size_t size, mi_singleton_align_t singleton_align, mi_page_t** ppage) {
  void* p = NULL;
  mi_lock(&subproc->theap_detached_lock) {
    mi_theap_t* const theap = mi_subproc_theap_detached_get_or_init(subproc);
    if (theap != NULL) { p = _mi_theap_malloc_zero(theap, size, singleton_align, ppage); }
  }
  mi_assert_internal(p==NULL || !_mi_meta_is_meta_page(subproc, mi_ptr_page(p)));
  return p;
}


/* -----------------------------------------------------------
  Sub process helpers
----------------------------------------------------------- */

mi_subproc_t* _mi_subproc_main(void) {
  return mi_process_metadata_field(mi_subproc_t, subproc_main);
}

bool _mi_subproc_is_main(mi_subproc_t* subproc) {
  const mi_process_metadata_t* const metadata = mi_process_get_sealed_once()->metadata;
  return (metadata != NULL && mi_addr(subproc) == mi_addr(&metadata->subproc_main));  // `metadata` has no memory tag
}

mi_subproc_t* _mi_subproc(void) {
  mi_theap_t* theap = _mi_theap_default();
  if (theap == NULL) {
    return _mi_subproc_main();
  }
  const mi_tld_t* const tld = mi_theap_tld(theap);  // read once (as a concurrent heap delete can detach the theap)
  if (tld != NULL && tld->subproc != NULL) {  // see issue #1289 and #1391
    return tld->subproc;
  }
  else {
    // a detached default theap (as another thread deleted its heap) has no tld but keeps its subproc
    mi_subproc_t* const subproc = mi_atomic_load_ptr_relaxed(mi_subproc_t,&theap->subproc);
    return (subproc==NULL ? _mi_subproc_main() : subproc);
  }
}

mi_heap_t* mi_heap_main(void) {
  return _mi_subproc_heap_main(_mi_subproc()); // don't use mi_theap_main_init_get() so this call works during process_init
}


mi_subproc_t* _mi_subproc_from_id(mi_subproc_id_t subproc_id) {
  return (mi_subproc_t*)(subproc_id._mi_subproc_id);
}

mi_subproc_id_t _mi_subproc_to_id(mi_subproc_t* subproc) {
  mi_subproc_id_t id = { subproc };
  return id;
}

mi_subproc_id_t mi_subproc_main(void) {
  return _mi_subproc_to_id(_mi_subproc_main());
}

mi_subproc_id_t mi_subproc_current(void) {
  return _mi_subproc_to_id(_mi_subproc());
}


/* -----------------------------------------------------------
  Sub process creation
----------------------------------------------------------- */


static mi_subproc_t* mi_subproc_init(mi_subproc_t* subproc) {
  subproc->subproc_seq = mi_atomic_increment_relaxed(&_mi_process.subprocs_created_count);
  mi_stats_header_init(&subproc->stats);
  mi_lock_init(&subproc->arena_reserve_lock);
  mi_lock_init(&subproc->heaps_lock);
  mi_lock_init(&subproc->theap_meta_lock);
  mi_lock_init(&subproc->theap_detached_lock);
  mi_lock(&_mi_process.subprocs_lock) {
    // push on subproc list (the list head is sealed and stored without memory tag)
    mi_subproc_t* const head = (mi_subproc_t*)mi_meta_load_maybe(mi_process_get_sealed()->subprocs);
    subproc->next = head;
    if (head!=NULL) { head->prev = subproc; }
    mi_process_sealed_t* const sealed = _mi_process_unseal();
    sealed->subprocs = (mi_subproc_t*)mi_ptr_memtag_meta(subproc);
    _mi_process_seal();
  }
  return subproc;
}

mi_subproc_id_t mi_subproc_new(void) {
  mi_thread_init();
  // sub-process meta data is allocated in the main subprocess as that outlives all other subprocesses
  mi_subproc_t* const subproc_main = _mi_subproc_main();
  mi_memid_t memid;
  mi_subproc_t* const subproc = (mi_subproc_t*)_mi_meta_zalloc(subproc_main, sizeof(mi_subproc_t), &memid);
  if (subproc == NULL) { return _mi_subproc_to_id(NULL); }
  subproc->memid  = memid;

  mi_memid_t theap_memid;
  mi_theap_t* const theap_meta = (mi_theap_t*)_mi_meta_zalloc(subproc_main, sizeof(mi_theap_t), &theap_memid);
  if (theap_meta==NULL) {
    _mi_meta_free(subproc_main, subproc, memid);
    return _mi_subproc_to_id(NULL);
  }
  theap_meta->memid = theap_memid;

  // init subproc
  mi_subproc_init(subproc);

  // init main heap
  mi_heap_t* heap_main = _mi_heap_new_for_subproc(subproc,0,true,false);
  if (heap_main==NULL) {
    _mi_meta_free(subproc_main, theap_meta, theap_meta->memid);
    mi_subproc_destroy(_mi_subproc_to_id(subproc));
    return _mi_subproc_to_id(NULL);
  }
  mi_assert_internal(subproc->heap_main == heap_main);

  // init meta theap
  mi_assert_internal(subproc_main->theap_meta!=NULL);
  mi_tld_t* const tld_detached = mi_theap_tld(subproc_main->theap_meta);
  mi_assert_internal(tld_detached!=NULL);
  mi_assert_internal(tld_detached->thread_id == MI_THREAD_ID_DETACHED);
  _mi_theap_meta_init(theap_meta,heap_main,tld_detached);
  subproc->theap_meta = theap_meta;

  return _mi_subproc_to_id(subproc);
}


/* -----------------------------------------------------------
  Sub process destruction
----------------------------------------------------------- */

// destroy all subproc resources including arena's, heap's etc.
static void mi_subproc_unsafe_destroy(mi_subproc_t* subproc, bool acquire_subprocs_lock)
{
  if (subproc==NULL) return;

  // remove from the subproc list
  mi_lock_maybe(&_mi_process.subprocs_lock, acquire_subprocs_lock) {
    mi_list_unlink_check(subproc, prev, next, mi_process_get_sealed()->subprocs, NULL);
    if (subproc->next!=NULL) { subproc->next->prev = subproc->prev;  }
    if (subproc->prev!=NULL) { subproc->prev->next = subproc->next;  }
    else {
      mi_process_sealed_t* const sealed = _mi_process_unseal();
      mi_assert_internal(mi_addr(sealed->subprocs)==mi_addr(subproc));
      sealed->subprocs = (mi_subproc_t*)mi_ptr_memtag_meta(subproc->next);
      _mi_process_seal();
    }
  }

  // destroy all subproc heaps
  mi_lock(&subproc->heaps_lock) {
    mi_heap_t* heap = subproc->heaps;
    while (heap != NULL) {
      mi_heap_t* next = heap->next;
      if (heap!=subproc->heap_main) { _mi_heap_force_destroy(heap, false /* don't re-acquire the heaps_lock */); }
      heap = next;
    }
    mi_assert_internal(subproc->heap_main==NULL || subproc->heaps == subproc->heap_main);
    if (subproc->heap_main!=NULL) {
      if (_mi_subproc_is_main(subproc)) {
        _mi_thread_locals_thread_done(); // release thread locals of the current thread (at process exit)
        _mi_thread_locals_done();
      }
      _mi_heap_force_destroy(subproc->heap_main, false /* don't re-acquire the heaps_lock */);  // no warning if destroying the main heap
    }
  }

  subproc->theap_meta = NULL;     // theap meta stats are merged during heap_destroy of the main heap
  subproc->theap_detached = NULL; // and so are the theap detached stats (and it is freed there as well)

  if (!_mi_subproc_is_main(subproc)) {
    // merge stats back into the main subproc
    _mi_stats_merge_into(&_mi_subproc_main()->stats, &subproc->stats);
  }

  // remove associated arenas
  _mi_arenas_unsafe_destroy_all(subproc);

  // show stats of the main process (at process end) before releasing the heaps lock
  if (_mi_subproc_is_main(subproc)) {
    if (mi_option_is_enabled(mi_option_show_stats) || mi_option_is_enabled(mi_option_verbose)) {
      mi_subproc_stats_print_out(mi_subproc_main(), NULL, NULL);
    }
  }

  // todo: should we refcount subprocesses?
  mi_lock_done(&subproc->arena_reserve_lock);
  mi_lock_done(&subproc->heaps_lock);
  mi_lock_done(&subproc->theap_meta_lock);
  mi_lock_done(&subproc->theap_detached_lock);
  _mi_meta_free(_mi_subproc_main(), subproc, subproc->memid);
  if (_mi_subproc_is_main(subproc)) {
    // for the main subproc, also release the global page map
    _mi_page_map_unsafe_destroy();
  }
}

void mi_subproc_destroy(mi_subproc_id_t subproc_id) {
  mi_subproc_t* subproc = _mi_subproc_from_id(subproc_id);
  if (subproc==NULL || _mi_subproc_is_main(subproc)) return;
  mi_subproc_unsafe_destroy(subproc, true /* take lock */);
}

// total count of initialized threads over all sub-processes; returns SIZE_MAX if the subprocs lock is in use
// (as this is called at process exit where threads may have been killed while holding it)
size_t _mi_subprocs_thread_count(void) {
  if (!mi_lock_try_acquire(&_mi_process.subprocs_lock)) return SIZE_MAX;
  size_t count = 0;
  for (mi_subproc_t* subproc = (mi_subproc_t*)mi_meta_load_maybe(mi_process_get_sealed()->subprocs); subproc != NULL; subproc = subproc->next) {
    count += mi_atomic_load_acquire(&subproc->thread_count);
  }
  mi_lock_release(&_mi_process.subprocs_lock);
  return count;
}

void _mi_subprocs_unsafe_destroy_all(void) {
  mi_lock(&_mi_process.subprocs_lock) {
    mi_subproc_t* subproc = (mi_subproc_t*)mi_meta_load_maybe(mi_process_get_sealed()->subprocs);
    while (subproc!=NULL) {
      mi_subproc_t* next = subproc->next;
      if (!_mi_subproc_is_main(subproc)) {
        mi_subproc_unsafe_destroy(subproc, false /* take subprocs lock */);
      }
      subproc = next;
    }
  }
  mi_subproc_unsafe_destroy(_mi_subproc_main(), true /* take subprocs lock */);
}


/* -----------------------------------------------------------
  Sub process various
----------------------------------------------------------- */

void mi_subproc_add_current_thread(mi_subproc_id_t subproc_id) {
  mi_subproc_t* subproc = _mi_subproc_from_id(subproc_id);
  mi_assert_internal(subproc!=NULL);
  if (subproc==NULL) return;
  mi_assert_internal(subproc->heap_main!=NULL);
  if (subproc->heap_main==NULL) return;
  mi_tld_t* const tld = _mi_thread_tld();
  if (tld!=NULL) {
    if (tld->subproc != subproc) {
      _mi_warning_message("unable to add thread to the subprocess as it was already in another subprocess (at %p)\n", tld->subproc);
    }
    return;
  }

  // initialize this thread tld & theap
  _mi_thread_init_with_heap(subproc->heap_main);
}


bool mi_subproc_visit_heaps(mi_subproc_id_t subproc_id, mi_heap_visit_fun* visitor, void* arg) {
  mi_subproc_t* subproc = _mi_subproc_from_id(subproc_id);
  if (subproc==NULL) return false;
  bool ok = true;
  mi_lock(&subproc->heaps_lock) {
    mi_heap_t* heap = subproc->heaps;
    while (heap!=NULL && ok) {
      const size_t seq   = heap->heap_seq;
      const size_t count = mi_atomic_load_relaxed(&subproc->heap_count);
      const size_t total = mi_atomic_load_relaxed(&subproc->heap_total_count);
      ok = (*visitor)(heap, arg);
      if (count == mi_atomic_load_relaxed(&subproc->heap_count) && total == mi_atomic_load_relaxed(&subproc->heap_total_count)) {
        heap = heap->next;
      }
      else {
        // the visitor created or deleted heaps (maybe this one); continue at the next heap in the `heap_seq` order
        heap = subproc->heaps;
        while (heap!=NULL && heap->heap_seq >= seq) { heap = heap->next; }
      }
    }
  }
  return ok;
}


mi_subproc_t* _mi_subproc_main_init(void) {
  // never destroyed as other threads may still use it after `exit` (until the OS terminates them, issue #1518)
  mi_lock_init(&_mi_process.subprocs_lock);
  mi_subproc_t* const subproc = _mi_subproc_main();
  subproc->memid = _mi_memid_create_static(subproc,sizeof(mi_subproc_t));
  mi_subproc_init(subproc);
  _mi_os_stats_bootstrap_merge(subproc);  // account for the OS allocation of the process meta data
  return subproc;
}


/* -----------------------------------------------------------
  Fork support

  In a forked child only the forking thread exists, so the theaps of all other
  threads are dead. The fork handler only marks this and the pages of the dead
  theaps are abandoned later on the generic allocation path. This is required as
  other threads may have been inside mimalloc at the time of the fork, leaving their
  data structures inconsistent; a child that only calls `exec` or `_exit` (as POSIX
  requires for multi-threaded programs) then never touches them.
  The fork handlers hold all process locks across the fork, and the thread local locks of
  dead threads are never taken in the child, so a child can keep allocating (and creating
  threads) without deadlocking on a lock held by a dead thread (issue #1556). The pages
  owned by dead threads are abandoned in the child (and memory they were updating may leak).
  However, a page that a dead thread had claimed (e.g. while freeing into an abandoned page)
  stays claimed, so deleting or destroying such a heap in the child may wait forever on it.

  On macOS, the child can see a torn snapshot of memory that other threads wrote
  concurrently with the fork (across separate mappings). In particular, the thread
  free lists of the pages of the forking thread, and abandoned pages, may be torn.
  libSystem allocates in the child before the pthread child handlers run, so the malloc
  zone `reinit_lock` (which runs before that) drops (and leaks) the thread free lists of
  the forking thread, and suspends reclaiming abandoned pages until the pthread child
  handler. (So on macOS the zone override is required for fork support.)
  It also marks the child as torn, since free arena slices may still have a guard
  page of a page that was allocated concurrently with the fork (see `arena/arena-page-alloc.c`).
----------------------------------------------------------- */


size_t _mi_fork_epoch(void) {
  return _mi_process.fork.epoch;
}

bool _mi_fork_is_torn(void) {
  return _mi_process.fork.torn;
}

bool _mi_fork_is_suspended(void) {
  return _mi_process.fork.suspended;
}

static bool mi_fork_theap_is_dead(const mi_theap_t* theap) {
  const mi_tld_t* const tld = mi_theap_tld(theap);
  return (tld != NULL && tld->thread_id != MI_THREAD_ID_DETACHED && tld->fork_epoch != _mi_process.fork.epoch);
}

// If `theap` belongs to a dead thread (in a forked child), remove it from the `heap` and abandon its pages.
// The theap and tld memory itself is not freed (nor its tld lock taken) as the (dead) thread lists may be inconsistent.
// The heap `theaps_lock` must be held.
bool _mi_fork_theap_abandon_dead(mi_heap_t* heap, mi_theap_t* theap) {
  if (!mi_fork_theap_is_dead(theap)) return false;
  theap->free_batch.enabled = false;
  _mi_theap_free_batch_collect(theap);
  mi_list_unlink_check(theap, hprev, hnext, heap->theaps, NULL);
  if (theap->hnext != NULL) { theap->hnext->hprev = theap->hprev; }
  if (theap->hprev != NULL) { theap->hprev->hnext = theap->hnext; }
                       else { heap->theaps = theap->hnext; }
  theap->hnext = NULL;
  theap->hprev = NULL;
  mi_theap_tld_set(theap, NULL);
  _mi_theap_abandon_owned_pages(theap);
  _mi_stats_merge_into(&heap->stats, &theap->stats);
  mi_atomic_store_ptr_release(mi_heap_t, &theap->heap, NULL);
  return true;
}

// Abandon the pages of dead theaps in a heap.
static bool mi_fork_heap_abandon_dead(mi_heap_t* heap) {
  if (!mi_lock_try_acquire(&heap->theaps_lock)) return false;
  mi_theap_t* theap = heap->theaps;
  while (theap != NULL) {
    mi_theap_t* const next = theap->hnext;
    _mi_fork_theap_abandon_dead(heap, theap);
    theap = next;
  }
  mi_lock_release(&heap->theaps_lock);
  return true;
}

// Called at thread initialization and regularly on the generic allocation path.
// Retried later if a lock is busy.
void _mi_fork_child_try_collect(void) {
  if mi_likely(mi_atomic_load_relaxed(&_mi_process.fork.pending) == 0) return;
  if (mi_atomic_exchange_acq_rel(&_mi_process.fork.pending, 0) == 0) return;
  bool done = false;
  if (mi_lock_try_acquire(&_mi_process.subprocs_lock)) {
    done = true;
    for (mi_subproc_t* subproc = (mi_subproc_t*)mi_meta_load_maybe(mi_process_get_sealed()->subprocs); subproc != NULL; subproc = subproc->next) {
      if (mi_lock_try_acquire(&subproc->heaps_lock)) {
        for (mi_heap_t* heap = subproc->heaps; heap != NULL; heap = heap->next) {
          if (!mi_fork_heap_abandon_dead(heap)) { done = false; }
        }
        mi_lock_release(&subproc->heaps_lock);
      }
      else {
        done = false;
      }
    }
    mi_lock_release(&_mi_process.subprocs_lock);
  }
  if (!done) { mi_atomic_store_release(&_mi_process.fork.pending, 1); }
}

#if defined(__APPLE__)
// Called on macOS in the child from the malloc zone `reinit_lock`.
void _mi_fork_child_zone(void) {
  _mi_process.fork.torn = true;
  _mi_process.fork.suspended = true;
  mi_theap_t* const theap_default = _mi_theap_default_or_main();
  if (!mi_theap_is_initialized(theap_default)) return;

  // suspend reclaiming abandoned pages (by allocation) of the default heap
  mi_heap_t* const heap = mi_theap_heap(theap_default);
  for (size_t bin = 0; bin < MI_BIN_COUNT; bin++) {
    _mi_process.fork.suspended_count[bin] = mi_atomic_exchange_relaxed(&heap->abandoned_count[bin], 0);
  }
  _mi_process.fork.suspended_heap = heap;

  // drop the thread free lists of the pages of the forking thread
  mi_tld_t* const tld = _mi_thread_tld();
  if (tld==NULL || !mi_lock_try_acquire(&tld->theaps_lock)) return;
  for (mi_theap_t* theap = tld->theaps; theap != NULL; theap = theap->tnext) {
    for (size_t bin = 0; bin <= MI_BIN_FULL; bin++) {
      for (mi_page_t* page = theap->pages[bin].first; page != NULL; page = page->next) {
        const mi_thread_free_t tf = mi_atomic_load_relaxed(&page->xthread_free);
        mi_atomic_store_relaxed(&page->xthread_free, mi_tf_create(NULL, mi_tf_is_owned(tf)));
      }
    }
  }
  mi_lock_release(&tld->theaps_lock);
}

// Resume reclaiming abandoned pages (adding as the count may have changed in the meantime)
static void mi_fork_child_resume_reclaim(void) {
  _mi_process.fork.suspended = false;
  mi_heap_t* const heap = _mi_process.fork.suspended_heap;
  if (heap == NULL) return;
  _mi_process.fork.suspended_heap = NULL;
  for (size_t bin = 0; bin < MI_BIN_COUNT; bin++) {
    mi_atomic_add_relaxed(&heap->abandoned_count[bin], _mi_process.fork.suspended_count[bin]);
  }
}
#endif

/* -----------------------------------------------------------
  Lock order (outer to inner); the reverse direction only uses a try-lock:
  - `_mi_process.subprocs_lock` -> `subproc->heaps_lock` -> `heap->theaps_lock`  (heap visits and subproc destroy)
  - `tld->theaps_lock` -> `heap->theaps_lock`  (thread exit, theap release, and quiescent abandon)
  - `heap->theaps_lock` -> `subproc->theap_detached_lock` -> `subproc->theap_meta_lock`
      -> `subproc->arena_reserve_lock` -> page map lock  (allocation, also from heap visitor callbacks)
  - `_mi_process.thread_locals_lock` -> main `theap_meta_lock`  (expanding the thread local slots)
  - leaf locks: `heap->os_abandoned_pages_lock`, `heap->qsbr_delayed_lock`, the page map lock,
    and the sealed lock (taken under the subprocs and thread locals locks).
----------------------------------------------------------- */

#if MI_USE_PTHREADS && !defined(__wasi__) && !defined(__EMSCRIPTEN__) && !MI_NO_PTHREAD_ATFORK
#define MI_FORK_HANDLERS  1
#else
#define MI_FORK_HANDLERS  0
#endif

#if MI_FORK_HANDLERS
#define mi_forall_subprocs(s)  for (mi_subproc_t* s = (mi_subproc_t*)mi_meta_load_maybe(mi_process_get_sealed()->subprocs); s != NULL; s = s->next)

static void mi_fork_lock(mi_lock_t* lock, bool acquire) {
  if (acquire) { mi_lock_acquire(lock); } else { mi_lock_release(lock); }
}

// Hold all process locks across a fork so a child never inherits a lock held by a dead thread (issue #1556).
// (the thread local `tld->theaps_lock` of dead threads is avoided in the child instead, see `_mi_fork_theap_abandon_dead`)
// The subprocs and heaps list locks are acquired first and released last; the others follow the lock order
// (where the thread locals lock is independent of the heap locks).
static bool mi_fork_locked;  // false after process done (as the locks may be destroyed)

static void mi_fork_locks(bool acquire) {
  if (acquire) {
    if (mi_atomic_load_relaxed(&_mi_process.process_done_is_called) != 0) return;
    mi_lock_acquire(&_mi_process.subprocs_lock);
    mi_forall_subprocs(subproc) { mi_lock_acquire(&subproc->heaps_lock); }
  }
  else if (!mi_fork_locked) return;
  mi_forall_subprocs(subproc) {
    for (mi_heap_t* heap = subproc->heaps; heap != NULL; heap = heap->next) {
      mi_fork_lock(&heap->theaps_lock, acquire);
      mi_fork_lock(&heap->os_abandoned_pages_lock, acquire);
      #if MI_QSBR
      mi_fork_lock(&heap->qsbr_delayed_lock, acquire);
      #endif
    }
  }
  mi_fork_lock(&_mi_process.thread_locals_lock, acquire);
  mi_forall_subprocs(subproc) { mi_fork_lock(&subproc->theap_detached_lock, acquire); }
  mi_forall_subprocs(subproc) { mi_fork_lock(&subproc->theap_meta_lock, acquire); }
  mi_forall_subprocs(subproc) { mi_fork_lock(&subproc->arena_reserve_lock, acquire); }
  mi_fork_lock(&mi_page_map()->lock, acquire);
  mi_fork_lock(_mi_process_get_sealed_lock(), acquire);
  mi_fork_locked = acquire;
  if (!acquire) {
    mi_forall_subprocs(subproc) { mi_lock_release(&subproc->heaps_lock); }
    mi_lock_release(&_mi_process.subprocs_lock);
  }
}

static void mi_fork_prepare(void) { mi_fork_locks(true); }
static void mi_fork_release(void) { mi_fork_locks(false); }
#endif

// Called in the child process right after a fork.
void _mi_fork_child(void) {
  #if MI_FORK_HANDLERS
  mi_fork_release();
  #endif
  #if defined(__APPLE__)
  mi_fork_child_resume_reclaim();
  #endif
  _mi_process.fork.epoch++;
  mi_tld_t* const tld = _mi_thread_tld();
  if (tld!=NULL) { tld->fork_epoch = _mi_process.fork.epoch; }  // the forking thread survives
  mi_atomic_store_release(&_mi_process.fork.pending, 1);
}

// Called at process initialization.
void _mi_fork_init(void) {
  #if MI_FORK_HANDLERS
  if (pthread_atfork(&mi_fork_prepare, &mi_fork_release, &_mi_fork_child) != 0) {
    _mi_warning_message("unable to register the pthread fork handler\n");
  }
  #endif
}