// In a -pthread -sWASM_WORKERS build, each Wasm Worker gets a struct pthread at
// the start of its stack buffer, linked into the global thread list. Tests
// that terminating the worker and freeing its stack buffer does not leave the
// thread list pointing into freed memory, which a later pthread_create()
// (-DKIND=0) or pthread_key_delete() (-DKIND=1) would then write to.

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <emscripten/emscripten.h>
#include <emscripten/wasm_worker.h>

#ifndef KIND
#define KIND 0
#endif

#define STACK_SIZE 4096

static void* thread_main(void* arg) {
  return NULL;
}

int main() {
  void* stack = aligned_alloc(16, STACK_SIZE);
  emscripten_wasm_worker_t w = emscripten_create_wasm_worker(stack, STACK_SIZE);
  emscripten_terminate_wasm_worker(w);
  free(stack);

  // Reuse the freed memory for unrelated data.
  unsigned char* buf = aligned_alloc(16, STACK_SIZE);
  printf("stack=%p buf=%p\n", stack, buf);
  memset(buf, 0xAA, STACK_SIZE);

#if KIND == 0
  pthread_t t;
  pthread_create(&t, NULL, thread_main, NULL);
  pthread_join(t, NULL);
#else
  pthread_key_t key;
  pthread_key_create(&key, NULL);
  pthread_key_delete(key);
#endif

  int corrupted = 0;
  for (int i = 0; i < STACK_SIZE; ++i) {
    if (buf[i] != 0xAA) {
      if (!corrupted) printf("unrelated heap data overwritten at offset %d\n", i);
      corrupted++;
    }
  }
  printf("%d bytes corrupted\n", corrupted);
  return corrupted ? 1 : 0;
}
