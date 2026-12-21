// In a -pthread -sWASM_WORKERS build, a Wasm Worker has its own pthread_t.
// Tests that work can be proxied to that pthread_t (-DKIND=0), and that an
// emscripten_proxy_callback() from a Wasm Worker to the main thread gets its
// completion callback back on the Wasm Worker (-DKIND=1).

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <emscripten/wasm_worker.h>

#ifndef KIND
#define KIND 0
#endif

static _Atomic(pthread_t) ww_thread;
static _Atomic int ran_on_worker;
static _Atomic int proxy_ret = -1;
static char stack[8192] __attribute__((aligned(16)));

static void task(void* arg) {
  ran_on_worker = emscripten_current_thread_is_wasm_worker() ? 1 : 2;
}

static void on_main(void* arg) {}

static void callback(void* arg) {
  ran_on_worker = emscripten_current_thread_is_wasm_worker() ? 1 : 2;
}

static void ww_main() {
  ww_thread = pthread_self();
#if KIND == 1
  proxy_ret = emscripten_proxy_callback(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), on_main, callback, NULL, NULL);
#endif
}

static void check(void* arg) {
  printf("proxy_ret=%d ran_on_worker=%d\n", proxy_ret, ran_on_worker);
  emscripten_force_exit(ran_on_worker == 1 ? 0 : 1);
}

static void poll(void* arg) {
  if (!ww_thread) {
    emscripten_set_timeout(poll, 10, NULL);
    return;
  }
#if KIND == 0
  proxy_ret = emscripten_proxy_async(emscripten_proxy_get_system_queue(), ww_thread, task, NULL);
#endif
  emscripten_set_timeout(check, 1000, NULL);
}

int main() {
  emscripten_wasm_worker_t w = emscripten_create_wasm_worker(stack, sizeof(stack));
  emscripten_wasm_worker_post_function_v(w, ww_main);
  poll(NULL);
  emscripten_exit_with_live_runtime();
}
