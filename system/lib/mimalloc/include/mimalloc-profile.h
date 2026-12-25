/* ----------------------------------------------------------------------------
Copyright (c) 2024-2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/
#pragma once
#ifndef MIMALLOC_PROFILE_H
#define MIMALLOC_PROFILE_H

#include "mimalloc.h"
#include <stdbool.h>  // bool
#include <stdint.h>   // uint64_t

//---------------------------------------------------------------------------
// Initial support for profiling hooks; still experimental
//---------------------------------------------------------------------------

#define MI_PROFILE_SAMPLE_DATA_MAX_SIZE  (1024)
#define MI_PROFILE_VERSION   2  // increased on every backward incompatible change

// User defined profiler; see `test_profile.c` for an example.
typedef struct mi_profiler_s mi_profiler_t;

// An (opaque) page of a heap
typedef struct mi_page_s mi_page_t;

// Profiler data is stored together with each sampled allocation (unless the `on_free` field in the profiler is NULL.)
typedef struct mi_profiler_sample_data_s {
  size_t user_data_size;        // size of the user_data (should be the `mi_profiler_t.sample_data_size`)
  void*  user_data[MI_PROFILE_SAMPLE_DATA_MAX_SIZE/sizeof(void*)];  // only the first `user_data_size` bytes are available
} mi_profiler_sample_data_t;

// Profiling callback invoked on each sampled allocation.
// A reallocation is sampled as a free followed by an allocation of the new size (but an unsampled allocation that shrinks in place is not sampled).
// Returns the (mean) sample rate in bytes for the next sample (or 0 to keep the current one).
typedef size_t (mi_cdecl mi_profiler_on_alloc_fun)(mi_profiler_t* profiler, mi_profiler_sample_data_t* profiler_data, void* ptr, size_t requested_size, size_t bytes_sample_rate, uint64_t bytes_since_last_sample, mi_heap_t* heap);

// Profiling callback invoked on a previously sampled allocation.
typedef void   (mi_cdecl mi_profiler_on_free_fun)(mi_profiler_t* profiler, mi_profiler_sample_data_t* profiler_data, void* ptr, mi_heap_t* heap);

// Profiling callback invoked on mi_profiler_snapshot()
typedef void   (mi_cdecl mi_profiler_on_snapshot_fun)(mi_profiler_t* profiler);

// The `on_page` event
typedef enum mi_on_page_event_e {
  MI_ON_PAGE_RESERVE,   // a fresh page will be allocated (`page` is NULL and `page_full_size` is the requested size)
  MI_ON_PAGE_ACQUIRE,   // a page is acquired for the heap
  MI_ON_PAGE_RELEASE    // a page is released from the heap
} mi_on_page_event_t;

// Called on page events of an attached heap (even while sampling is stopped, possibly concurrently).
// To balance, only count acquisitions and releases. Returning `false` on a reserve or acquire vetoes the page (as out-of-memory).
// The `page_full_size` of an acquire or release excludes uncommitted reserved memory; a page that grows in place
// is reported as a release of the old size followed by an acquire of the new size (which cannot be vetoed).
// The callback must not allocate from or free to the profiled heap on the calling thread (as it can be called during
// internal page queue traversals); using other heaps is fine. Note: when profiling `mi_heap_main()` this includes `malloc`/`free`.
// See `mi_heap_profile` for the lifetime rules.
typedef bool (mi_cdecl mi_profiler_on_page_fun)(mi_profiler_t* profiler, mi_on_page_event_t event, size_t page_full_size, size_t block_size, const mi_page_t* page, mi_heap_t* heap);

// A profiler
// All fields are considered immutable such that they can be copied and accessed concurrently. All fields except `version` can be NULL/0.
struct mi_profiler_s {
  size_t                              version;               // must be `MI_PROFILE_VERSION` (or the profiler cannot be attached)
  const char*                         name;                  // name of the profiler (used in messages)
  void*                               reserved;              // opaque; reserved by mimalloc

  size_t                              sample_data_size;      // size of required profiler data for each sampled allocation (or zero for no data)
  size_t                              initial_sample_rate;   // initial sample rate in bytes, or 0 to use `MIMALLOC_PROFILE_SAMPLE_RATE` (512 KiB by default) (can be adjusted by `on_alloc`)
  bool                                use_fixed_sample_rate; // use the sample rate as is instead of a randomized (Poisson) rate with that mean (except for a rate of 1 which is always fixed)

  mi_profiler_on_alloc_fun*           on_alloc;              // called on a sampled allocation (may be called concurrently)
  mi_profiler_on_free_fun*            on_free;               // called when an allocation, sampled by this profiler since it was last attached, is freed (may be called concurrently; `mi_heap_delete` waits for such calls, and deleting or destroying a heap from a profiler callback is an error)
  void*                               reserved1;             // reserved by mimalloc
  mi_profiler_on_snapshot_fun*        on_snapshot;           // called on mi_profiler_snapshot() (only one thread at a time)
  mi_profiler_on_page_fun*            on_page;               // called when a page is acquired for or released from a heap the profiler is attached to (even while sampling is stopped)
  void*                               reserved3;             // reserved by mimalloc
  // ... more user fields allowed
};

// Exported definitions
#ifdef __cplusplus
extern "C" {
#endif

// attach a profiler to a particular heap only (this stops the profiler; use `mi_profiler_start` to start sampling).
// Multiple profilers (up to 4 by default) can be attached at the same time where each samples at its own rate.
// Fails if the profiler is already attached, or if no more profilers can be attached. Use NULL to detach all profilers.
// `on_free` is only called for allocations sampled by the profiler after it was (last) attached;
// this makes it safe to switch profilers, or to re-attach a profiler after re-initializing its state.
// A profiler with `on_page` must be attached before the heap allocates and stay attached until the heap is deleted
// or destroyed; otherwise acquisitions and releases do not balance.
// All releases are reported before `mi_heap_delete` or `mi_heap_destroy` returns, including those of concurrent frees.
mi_decl_export bool mi_heap_profile(mi_heap_t* heap, mi_profiler_t* profiler);

// detach a profiler from a particular heap (or all profilers if `profiler` is NULL); returns `true` if it was attached (or if `profiler` is NULL).
mi_decl_export bool mi_heap_profile_detach(mi_heap_t* heap, mi_profiler_t* profiler);

// disable profiling for a particular heap; useful for a heap that the profiler uses itself for metadata.
mi_decl_export void mi_heap_profile_disable(mi_heap_t* heap);

// attach a profiler to any (current and future) heaps in a sub-process (unless those heaps disabled profiling) (see `mi_heap_profile`)
mi_decl_export bool mi_subproc_profile(mi_subproc_id_t subproc_id, mi_profiler_t* profiler);

// detach a profiler from a sub-process and its heaps (or all profilers if `profiler` is NULL); returns `true` if it was attached (or if `profiler` is NULL).
mi_decl_export bool mi_subproc_profile_detach(mi_subproc_id_t subproc_id, mi_profiler_t* profiler);

// attach a profiler to any heaps in the main sub-process (use NULL to detach all profilers)
mi_decl_export bool mi_profile(mi_profiler_t* profiler);

// detach a profiler from the main sub-process (or all profilers if `profiler` is NULL); returns `true` if it was attached (or if `profiler` is NULL).
mi_decl_export bool mi_profile_detach(mi_profiler_t* profiler);

// start sampling; returns whether the profiler was already running (not a success flag)
mi_decl_export bool mi_profiler_start(mi_profiler_t* profiler);

// end sampling; returns whether the profiler was running (but `on_free` is still called for sampled allocations until the profiler is detached).
// Note: a profiler can only be deleted once it is detached and no other threads may still use it (call `on_free`).
mi_decl_export bool mi_profiler_stop(mi_profiler_t* profiler);

// snapshot the current profile (may be called concurrently but only one thread will actually call the snapshot callback)
mi_decl_export void mi_profiler_snapshot(mi_profiler_t* profiler);

// builtin pprof compatible profiler
//
// With MI_SECURE=0 (and MI_SECURE_ENV=0), the builtin profiler can also be activated using environment variables as:
// `MIMALLOC_PROFILE=<base_file_name>`
// (and optionally `MIMALLOC_PROFILE_ALLOC_INTERVAL=<bytes>`, `MIMALLOC_PROFILE_INUSE_INTERVAL=<bytes>`, or
//   `MIMALLOC_PROFILE_TIME_INTERVAL=<seconds>` to periodically snapshot while the program is running).
//
// You can also start it programmatically using `mi_pprof_profiler_new` and `mi_profiler_start`:
// ```c
// #include <mimalloc.h>
// #include <mimalloc-profile.h>

// int main(void) {
//   mi_profiler_t* prof = mi_pprof_profiler_new(
//       512 * 1024,    // sample roughly every 512 KiB
//       "myprofile",   // output basename; protobuf format
//       0, 0, 0);      // no automatic snapshots
//   if (prof == NULL) return 1;
//
//   if (!mi_profile(prof)) {
//     mi_pprof_profiler_delete(prof);
//     return 1;
//   }
//   mi_profiler_start(prof);
//
//   // Run your workload here; join worker threads before cleanup.
//
//   mi_profiler_stop(prof);
//   mi_profiler_snapshot(prof);
//   mi_profile_detach(prof);          // detach before deleting
//   mi_pprof_profiler_delete(prof);
//   return 0;
// }
// ```
//
// `base_file_name` selects the text snapshot format if it ends in `.heap` or `.text` (the extension is
// stripped); any other extension, or none, uses the default (protobuf) snapshot format.
// `alloc_interval_size`, if >0, automatically snapshots every that many allocated bytes.
// `inuse_interval_size`, if >0, automatically snapshots every time the in-use bytes grow by that many bytes.
// `time_interval_secs`, if >0, automatically snapshots every that many seconds (checked from allocation events).
mi_decl_export mi_profiler_t* mi_pprof_profiler_new(size_t initial_threshold, const char* base_file_name, size_t alloc_interval_size, size_t inuse_interval_size, size_t time_interval_secs);
mi_decl_export void mi_pprof_profiler_delete(mi_profiler_t* profiler);

// builtin USDT profiler (on Linux x64 and arm64)
//
// Fires the `mimalloc:sample_alloc(ptr,size,weight)` and `mimalloc:sample_free(ptr,size,weight)` USDT probes on
// sampled allocations for tracers like `bpftrace`. Sampling starts automatically when a tracer attaches to one of the
// probes (and stops when it detaches), except in secure mode or elevated processes.
//
// Calling `mi_usdt_profiler_new` creates a new USDT profiler (with a mean `sample_rate` in bytes, or 0 to use the
// `MIMALLOC_PROFILE_SAMPLE_RATE` option) and disables automatic activation (ending an automatically started session)
// such that the profiler can be attached to the process (or a specific heap using `mi_heap_profile`) and started explicitly:
// ```c
// #include <mimalloc.h>
// #include <mimalloc-profile.h>
//
// int main(void) {
//   mi_profiler_t* prof = mi_usdt_profiler_new(0);  // 0: use `MIMALLOC_PROFILE_SAMPLE_RATE` (512 KiB by default)
//   if (prof == NULL) return 1;                     // USDT probes are not supported
//   if (!mi_profile(prof)) {                        // fails if no more profilers can be attached
//     mi_usdt_profiler_delete(prof);
//     return 1;
//   }
//   mi_profiler_start(prof);
//
//   // Run your workload here; join worker threads before cleanup.
//
//   mi_profiler_stop(prof);
//   mi_profile_detach(prof);                        // detach before deleting
//   mi_usdt_profiler_delete(prof);
//   return 0;
// }
// ```
mi_decl_export mi_profiler_t* mi_usdt_profiler_new(size_t sample_rate);
mi_decl_export void mi_usdt_profiler_delete(mi_profiler_t* profiler);


#ifdef __cplusplus
}
#endif

#endif // MIMALLOC_PROFILE_H
