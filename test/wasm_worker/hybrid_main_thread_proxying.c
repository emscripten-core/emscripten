// In a -pthread -sWASM_WORKERS build, tests that operations that pthreads
// proxy to the main thread are proxied there from a Wasm Worker too.
//   -DKIND=0: MAIN_THREAD_EM_ASM should run on the main thread.
//   -DKIND=1: a file the Wasm Worker writes should be visible to the main
//             thread (the FS lives on the main thread).
//   -DKIND=2: printf() should reach the main thread's Module.print.

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/wasm_worker.h>

#ifndef KIND
#define KIND 0
#endif

static _Atomic int done;
static _Atomic int result = -1;
static char stack[16384] __attribute__((aligned(16)));

static void ww_main() {
#if KIND == 0
  result = MAIN_THREAD_EM_ASM_INT(return typeof window != 'undefined');
#elif KIND == 1
  FILE* f = fopen("/written_by_worker.txt", "w");
  fputs("hello", f);
  fclose(f);
#else
  printf("hello from wasm worker\n");
#endif
  done = 1;
}

static void check(void* arg) {
  if (!done) {
    emscripten_set_timeout(check, 10, NULL);
    return;
  }
#if KIND == 0
  int ok = result == 1;
#elif KIND == 1
  char buf[16] = {};
  FILE* f = fopen("/written_by_worker.txt", "r");
  if (f) {
    fgets(buf, sizeof(buf), f);
    fclose(f);
  }
  result = !strcmp(buf, "hello");
  int ok = result;
#else
  int ok = EM_ASM_INT(return order.includes('hello from wasm worker'));
#endif
  printf("result=%d\n", result);
  emscripten_force_exit(ok ? 0 : 1);
}

int main() {
  emscripten_wasm_worker_t w = emscripten_create_wasm_worker(stack, sizeof(stack));
  emscripten_wasm_worker_post_function_v(w, ww_main);
  check(NULL);
  emscripten_exit_with_live_runtime();
}
