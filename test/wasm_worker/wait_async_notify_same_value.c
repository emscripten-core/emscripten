// Tests that emscripten_atomic_wait_async() is woken up by
// emscripten_atomic_notify() even when the notifier does not change the value
// at the address (as Atomics.notify() does). Run with and without the
// Atomics.waitAsync polyfill.

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <emscripten/atomic.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/wasm_worker.h>

static _Atomic uint32_t addr;
static _Atomic int woken = -1;

static void worker_main() {
  // Spin for 100ms so the main thread is surely waiting by now.
  double t = emscripten_get_now();
  while (emscripten_get_now() - t < 100) {}
  emscripten_atomic_notify((void*)&addr, EMSCRIPTEN_NOTIFY_ALL_WAITERS);
}

static void wait_done(int32_t* address, uint32_t value, ATOMICS_WAIT_RESULT_T result, void* arg) {
  woken = result;
}

static void check(void* arg) {
  printf("woken=%d\n", woken);
  emscripten_force_exit(woken == ATOMICS_WAIT_OK ? 0 : 1);
}

int main() {
  emscripten_atomic_wait_async((void*)&addr, 0, wait_done, NULL, 2000);
  emscripten_wasm_worker_post_function_v(emscripten_malloc_wasm_worker(1024), worker_main);
  emscripten_set_timeout(check, 2500, NULL);
  emscripten_exit_with_live_runtime();
}
