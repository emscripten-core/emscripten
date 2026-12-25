/* ----------------------------------------------------------------------------
Copyright (c) 2026, Microsoft Research, Daan Leijen
This is free software; you can redistribute it and/or modify it under the
terms of the MIT license. A copy of the license can be found in the file
"LICENSE" at the root of this distribution.
-----------------------------------------------------------------------------*/

// ---------------------------------------------------------------------------
// A minimal profiler that fires USDT probes on sampled allocations, such that
// external tools (like `bpftrace` or eBPF based profilers) can capture stack traces.
// Sampling is activated automatically once a tracer attaches to one of the probes:
//
//   mimalloc:sample_alloc(ptr, size, weight)  -- a sampled allocation of `size` requested bytes, representing the
//                                                `weight` bytes allocated (in block sizes) since the previous sample.
//   mimalloc:sample_free(ptr, size, weight)   -- a sampled allocation is freed.
//
// The sample rate is set by `MIMALLOC_PROFILE_SAMPLE_RATE` (512 KiB by default).
// Sampling is never activated in secure mode or in elevated (setuid/setgid) processes.
// Calling `mi_usdt_profiler_new()` disables auto activation so a new profiler can be attached and started explicitly.
// For example, to sum the sampled allocated bytes per stack trace:
//   bpftrace -p <pid> -e 'usdt:<path>/libmimalloc.so:mimalloc:sample_alloc { @[ustack] = sum(arg2); }'
//
// The probes are emitted directly as `.note.stapsdt` ELF notes (as `<sys/sdt.h>`
// does) so there are no build dependencies. Both probes share a semaphore that is
// incremented by the kernel (or tracer) for each attached probe; we poll it periodically
// from the generic malloc path to start (or stop) sampling.
// ---------------------------------------------------------------------------

#include "mimalloc.h"
#include "mimalloc-profile.h"
#include "mimalloc/util/options.h"           // mi_option_profile_sample_rate
#include "mimalloc/profile/sample-profile.h"  // _mi_profiler_auto_activate
#include "mimalloc/prim/prim-mte.h"           // mi_ptr_memtag_meta
#include "mimalloc/heap/process.h"            // mi_process_get_sealed()->profile_auto_profiler

#if MI_USDT

// Incremented for each attached probe
mi_decl_hidden volatile unsigned short _mi_usdt_semaphore __attribute__((section(".probes"), used)) = 0;

// A probe site is a `nop` with a note that describes its address and its (64-bit register) arguments
#define mi_usdt_probe3(name,a1,a2,a3) \
  __asm__ __volatile__ ( \
    "990: nop\n" \
    ".pushsection .note.stapsdt,\"\",\"note\"\n" \
    ".balign 4\n" \
    ".4byte 992f-991f, 994f-993f, 3\n" \
    "991: .asciz \"stapsdt\"\n" \
    "992: .balign 4\n" \
    "993: .8byte 990b, _.stapsdt.base, _mi_usdt_semaphore\n" \
    ".asciz \"mimalloc\"\n" \
    ".asciz \"" #name "\"\n" \
    ".asciz \"8@%0 8@%1 8@%2\"\n" \
    "994: .balign 4\n" \
    ".popsection\n" \
    ".ifndef _.stapsdt.base\n" \
    ".pushsection .stapsdt.base,\"aG\",\"progbits\",.stapsdt.base,comdat\n" \
    ".weak _.stapsdt.base\n" \
    ".hidden _.stapsdt.base\n" \
    "_.stapsdt.base: .space 1\n" \
    ".size _.stapsdt.base, 1\n" \
    ".popsection\n" \
    ".endif\n" \
    :: "r"((uint64_t)(a1)), "r"((uint64_t)(a2)), "r"((uint64_t)(a3)) )

static size_t mi_cdecl mi_usdt_on_alloc(mi_profiler_t* profiler, mi_profiler_sample_data_t* data, void* p, size_t size, size_t sample_rate, uint64_t weight, mi_heap_t* heap) {
  MI_UNUSED(sample_rate); MI_UNUSED(heap);
  if (data!=NULL) {  // remember for `sample_free`
    data->user_data[0] = (void*)size;
    data->user_data[1] = (void*)(uintptr_t)weight;
  }
  mi_usdt_probe3(sample_alloc, (uintptr_t)p, size, weight);
  return profiler->initial_sample_rate;
}

static void mi_cdecl mi_usdt_on_free(mi_profiler_t* profiler, mi_profiler_sample_data_t* data, void* p, mi_heap_t* heap) {
  MI_UNUSED(profiler); MI_UNUSED(heap);
  mi_usdt_probe3(sample_free, (uintptr_t)p, (uintptr_t)data->user_data[0], (uintptr_t)data->user_data[1]);
}

static const mi_profiler_t mi_usdt_template = { MI_PROFILE_VERSION, "usdt", NULL, 2*sizeof(void*), 0, false, &mi_usdt_on_alloc, &mi_usdt_on_free, NULL, NULL, NULL, NULL };

static mi_profiler_t* mi_usdt_alloc(size_t sample_rate) {
  mi_profiler_t* const prof = mi_malloc_tp(mi_profiler_t);
  if (prof==NULL) return NULL;
  *prof = mi_usdt_template;
  prof->initial_sample_rate = (sample_rate > 0 ? sample_rate : mi_option_get_size(mi_option_profile_sample_rate));
  return prof;
}

mi_profiler_t* mi_usdt_profiler_new(size_t sample_rate) {
  _mi_profiler_auto_disable();
  return mi_usdt_alloc(sample_rate);
}

void mi_usdt_profiler_delete(mi_profiler_t* profiler) {
  if (profiler == NULL) return;
  if (profiler->on_alloc != &mi_usdt_on_alloc || profiler == _mi_profiler_auto()) {
    _mi_warning_message("mi_usdt_profiler_delete: cannot delete a profiler that was not created by mi_usdt_profiler_new\n");
    return;
  }
  mi_free(profiler);
}

// Install the auto activation profiler (kept until process termination, see `_mi_usdt_profiler_done`)
static void mi_usdt_auto_profiler_init(void) {
  mi_profiler_t* const fresh = mi_usdt_alloc(0);
  if (fresh == NULL) return;
  mi_process_sealed_t* const sealed = _mi_process_unseal();
  const bool install = (sealed->profile_auto_profiler == NULL && !sealed->profile_auto_disabled);
  if (install) {
    sealed->profile_auto_profiler = (mi_profiler_t*)mi_ptr_memtag_meta(fresh);  // store without memory tag
  }
  _mi_process_seal();
  if (!install) { mi_free(fresh); }  // lost the race (or disabled concurrently)
}

void _mi_profiler_auto_check(void) {
  if (mi_process_get_sealed()->profile_auto_disabled) return;
  const bool enable = (_mi_usdt_semaphore != 0);
  if (enable && _mi_profiler_auto() == NULL) {
    mi_usdt_auto_profiler_init();
  }
  _mi_profiler_auto_activate(enable);
}

void _mi_usdt_profiler_done(void) {
  mi_free(_mi_profiler_auto_done());
}

#else

mi_profiler_t* mi_usdt_profiler_new(size_t sample_rate) {
  MI_UNUSED(sample_rate);
  return NULL;
}

void mi_usdt_profiler_delete(mi_profiler_t* profiler) {
  MI_UNUSED(profiler);
}

void _mi_profiler_auto_check(void) {
  // nothing
}

void _mi_usdt_profiler_done(void) {
  // nothing
}

#endif
