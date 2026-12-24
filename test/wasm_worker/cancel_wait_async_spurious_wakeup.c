// The main thread cancels one of its own asynchronous waits. That must not
// wake up other waiters on the same address: neither a Wasm Worker that waits
// synchronously, nor another asynchronous wait of the main thread. Nobody
// changes or notifies the address in this test, so both should time out.

#include <emscripten/atomic.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/wasm_worker.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

int32_t addr = 0;
_Atomic int worker_result = -1;
int async_result = -1;

void worker_wait() {
  worker_result = emscripten_atomic_wait_u32(&addr, 0, 2000 * 1000000LL);
}

void async_wait_done(int32_t* address, uint32_t value, ATOMICS_WAIT_RESULT_T result, void* user_data) {
  if (user_data) async_result = result;
}

void check(void* arg) {
  printf("worker wait result: %d, async wait result: %d\n", worker_result, async_result);
  int ok = worker_result == ATOMICS_WAIT_TIMED_OUT && async_result == ATOMICS_WAIT_TIMED_OUT;
  emscripten_force_exit(ok ? 0 : 1);
}

void cancel(void* token) {
  emscripten_atomic_cancel_wait_async((ATOMICS_WAIT_TOKEN_T)(intptr_t)token);
  emscripten_set_timeout(check, 2500, NULL);
}

int main() {
  emscripten_wasm_worker_post_function_v(emscripten_malloc_wasm_worker(1024), worker_wait);
  ATOMICS_WAIT_TOKEN_T token = emscripten_atomic_wait_async(&addr, 0, async_wait_done, NULL, EMSCRIPTEN_WAIT_ASYNC_INFINITY);
  emscripten_atomic_wait_async(&addr, 0, async_wait_done, (void*)1, 2000);
  emscripten_set_timeout(cancel, 500, (void*)(intptr_t)token);
  emscripten_exit_with_live_runtime();
}
