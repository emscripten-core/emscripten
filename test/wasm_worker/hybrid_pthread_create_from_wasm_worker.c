// In a -pthread -sWASM_WORKERS build, tests that a Wasm Worker can create and
// join a pthread, and that the pthread's proxied work (here a printf) reaches
// the main thread.

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/wasm_worker.h>

static _Atomic int thread_ran;
static _Atomic int result = -1;
static char stack[16384] __attribute__((aligned(16)));

static void* thread_main(void* arg) {
  thread_ran = 1;
  printf("hello from a pthread created by a wasm worker\n");
  return NULL;
}

static void ww_main() {
  pthread_t t;
  int rc = pthread_create(&t, NULL, thread_main, NULL);
  if (rc == 0) rc = pthread_join(t, NULL);
  result = rc;
}

static void check(void* arg) {
  if (result == -1) {
    emscripten_set_timeout(check, 10, NULL);
    return;
  }
  int printed = EM_ASM_INT(return order.includes('hello from a pthread created by a wasm worker'));
  printf("result=%d thread_ran=%d printed=%d\n", result, thread_ran, printed);
  emscripten_force_exit(result == 0 && thread_ran && printed ? 0 : 1);
}

int main() {
  emscripten_wasm_worker_t w = emscripten_create_wasm_worker(stack, sizeof(stack));
  emscripten_wasm_worker_post_function_v(w, ww_main);
  check(NULL);
  emscripten_exit_with_live_runtime();
}
