// Worker 1 holds a lock. The main thread waits for it asynchronously, and then
// worker 2 waits for it synchronously. When worker 1 releases the lock, the
// main thread is busy and does not return to its event loop for a while. The
// lock is then free, so worker 2 should be able to take it in the meantime.

#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/threading.h>
#include <emscripten/wasm_worker.h>
#include <stdio.h>
#include <stdlib.h>

emscripten_lock_t lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;
_Atomic int worker2_acquired;

void hold_lock() {
  emscripten_lock_waitinf_acquire(&lock);
  emscripten_wasm_worker_sleep(1000 * 1000000LL);
  emscripten_lock_release(&lock);
}

void acquire_lock() {
  emscripten_lock_waitinf_acquire(&lock);
  worker2_acquired = 1;
  emscripten_lock_release(&lock);
}

void main_acquired(volatile void* addr, uint32_t val, ATOMICS_WAIT_RESULT_T result, void* user_data) {
  emscripten_lock_release(&lock);
}

void busy_main_thread(void* arg) {
  // Stay busy past the time worker 1 releases the lock.
  double end = emscripten_get_now() + 2000;
  while (emscripten_get_now() < end && !worker2_acquired) {}
  printf("worker 2 acquired the lock while the main thread was busy: %d\n", worker2_acquired);
  emscripten_force_exit(worker2_acquired ? 0 : 1);
}

void start_waiters(void* arg) {
  emscripten_lock_async_acquire(&lock, main_acquired, NULL, EMSCRIPTEN_WAIT_ASYNC_INFINITY);
  emscripten_wasm_worker_post_function_v(emscripten_malloc_wasm_worker(1024), acquire_lock);
  emscripten_set_timeout(busy_main_thread, 200, NULL);
}

int main() {
  emscripten_wasm_worker_post_function_v(emscripten_malloc_wasm_worker(1024), hold_lock);
  emscripten_set_timeout(start_waiters, 200, NULL);
  emscripten_exit_with_live_runtime();
}
