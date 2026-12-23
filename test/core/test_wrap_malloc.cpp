// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <cassert>
#include <new>

#include <emscripten/console.h>
#include <emscripten/heap.h>

int totalAllocs;
int totalFrees;

void *operator new[](std::size_t n, const std::nothrow_t &) noexcept {
  ++totalAllocs;
  void *ptr = emscripten_builtin_malloc(n);
  emscripten_console_logf("Allocated %zu bytes, got %p. %d pointers allocated total.", n, ptr, totalAllocs);
  return ptr;
}

void operator delete[](void *p) noexcept {
  ++totalFrees;
  emscripten_builtin_free(p);
  emscripten_console_logf("Freed ptr %p, %d pointers freed total.", p, totalFrees);
}

int main() {
  // Reset these globals here, to ignore any allocations during startup by the
  // system
  totalAllocs = 0;
  totalFrees = 0;

  for (int i = 0; i < 20; ++i) {
    char *ptr = new (std::nothrow) char[1024 * 1024];
    // Make sure we do something with the pointer do ensure the optimizer
    // doesn't completely remove the allocation.
    emscripten_console_logf("allocated: %p", ptr);
    delete[] ptr;
  }

  emscripten_console_logf("totalAllocs: %d", totalAllocs);
  emscripten_console_logf("totalFrees: %d", totalFrees);
  assert(totalAllocs == 20);
  assert(totalFrees == 20);
  emscripten_console_logf("done");
  return 0;
}
