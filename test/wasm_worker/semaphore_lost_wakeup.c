// Worker 1 waits to acquire two resources from an empty semaphore, and after
// that worker 2 waits to acquire one. Releasing one resource must let worker 2
// proceed, even though worker 1 still cannot.

#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/threading.h>
#include <emscripten/wasm_worker.h>
#include <stdio.h>
#include <stdlib.h>

emscripten_semaphore_t sem = (emscripten_semaphore_t)0;
_Atomic int acquired[3];

void waiter(int id, int num) {
  emscripten_semaphore_waitinf_acquire(&sem, num);
  acquired[id] = 1;
}

void check(void* arg) {
  printf("worker 1 acquired: %d, worker 2 acquired: %d\n", acquired[1], acquired[2]);
  emscripten_force_exit(acquired[2] ? 0 : 1);
}

void release_one(void* arg) {
  emscripten_semaphore_release(&sem, 1);
  emscripten_set_timeout(check, 1000, NULL);
}

void start_worker2(void* arg) {
  emscripten_wasm_worker_post_function_vii(emscripten_malloc_wasm_worker(1024), waiter, 2, 1);
  emscripten_set_timeout(release_one, 500, NULL);
}

int main() {
  emscripten_wasm_worker_post_function_vii(emscripten_malloc_wasm_worker(1024), waiter, 1, 2);
  emscripten_set_timeout(start_worker2, 500, NULL);
  emscripten_exit_with_live_runtime();
}
