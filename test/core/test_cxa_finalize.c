/*
 * Copyright 2026 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

extern int __cxa_atexit(void (*)(void*), void*, void*);
extern void __cxa_finalize(void*);

static int dso_a, dso_b;
static int results[36];
static size_t count;

static void record(void* arg) {
  assert(count < sizeof(results) / sizeof(results[0]));
  results[count++] = (intptr_t)arg;
}

static void register_another(void* arg) {
  record(arg);
  assert(__cxa_atexit(record, (void*)35, &dso_a) == 0);
}

int main(void) {
  for (intptr_t i = 0; i < 34; ++i) {
    assert(__cxa_atexit(record, (void*)i, i % 2 ? &dso_a : &dso_b) == 0);
  }
  assert(__cxa_atexit(register_another, (void*)34, &dso_a) == 0);

  __cxa_finalize(&dso_a);
  assert(count == 19);
  assert(results[0] == 34 && results[1] == 35);
  for (int i = 0; i < 17; ++i) {
    assert(results[i + 2] == 33 - 2 * i);
  }

  __cxa_finalize(&dso_a);
  assert(count == 19);

  __cxa_finalize(NULL);
  assert(count == 36);
  for (int i = 0; i < 17; ++i) {
    assert(results[i + 19] == 32 - 2 * i);
  }
  __cxa_finalize(NULL);
  assert(count == 36);
  puts("ok");
}
