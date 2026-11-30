/*
 * Copyright 2026 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

// Tests that the memory profiler (--memoryprofiler) reports the location and
// the size of the static memory area correctly, both when the static data is
// placed after the stack (the default in unoptimized builds) and when it is
// placed before the stack.

#include <stdint.h>
#include <emscripten.h>

extern char __global_base;
extern char __data_end;

int main(void) {
  // The static memory area begins at __global_base.  It ends at the first
  // 16-byte boundary at or after __data_end, which is where either the stack
  // or the dynamic memory area begins.
  uintptr_t begin = (uintptr_t)&__global_base;
  uintptr_t end = ((uintptr_t)&__data_end + 15) & ~(uintptr_t)15;

  int ok = EM_ASM_INT({
    emscriptenMemoryProfiler.updateUi();
    var html = document.getElementById('memoryprofiler_summary').innerHTML;
    var match = /STATIC memory area size: (.*?)[.] GLOBAL_BASE: 0x([0-9a-f]+)/.exec(html);
    if (!match) {
      console.error('static memory area not found in: ' + html);
      return 0;
    }
    var expectedSize = emscriptenMemoryProfiler.formatBytes($1 - $0);
    if (match[1] != expectedSize) {
      console.error(`UI shows static memory area size ${match[1]}, expected ${expectedSize}`);
      return 0;
    }
    var globalBase = parseInt(match[2], 16);
    if (globalBase != $0) {
      console.error(`UI shows GLOBAL_BASE ${globalBase}, expected ${$0}`);
      return 0;
    }
    return 1;
  }, (double)begin, (double)end);

  return ok ? 0 : 1;
}
