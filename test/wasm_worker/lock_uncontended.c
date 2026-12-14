#include <assert.h>
#include <emscripten/threading.h>
#include <stdbool.h>
#include <stdio.h>

#ifdef __EMSCRIPTEN_PTHREADS__
#include <pthread.h>
#else
#include <emscripten/emscripten.h>
#include <emscripten/wasm_worker.h>
#endif

// Tests repeated uncontended acquire/release cycles across lock variants so
// fast-path releases leave the lock cleanly unlocked.

emscripten_lock_t lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;

void worker_fn(void) {
  for (int i = 0; i < 1000; i++) {
    emscripten_lock_waitinf_acquire(&lock);
    assert(!emscripten_lock_try_acquire(&lock));
    assert(!emscripten_lock_wait_acquire(&lock, 0));
    emscripten_lock_release(&lock);

    assert(emscripten_lock_try_acquire(&lock));
    emscripten_lock_release(&lock);

    assert(emscripten_lock_wait_acquire(&lock, 0));
    emscripten_lock_release(&lock);

    emscripten_lock_busyspin_waitinf_acquire(&lock);
    emscripten_lock_release(&lock);

    assert(emscripten_lock_busyspin_wait_acquire(&lock, 0));
    emscripten_lock_release(&lock);
  }
}

#ifdef __EMSCRIPTEN_PTHREADS__
void* pthread_entry(void* arg) {
  worker_fn();
  return NULL;
}
#else
void do_exit(void) {
  emscripten_terminate_all_wasm_workers();
  printf("done\n");
  emscripten_force_exit(0);
}

void wasm_worker_entry(void) {
  worker_fn();
  emscripten_wasm_worker_post_function_v(EMSCRIPTEN_WASM_WORKER_ID_PARENT, do_exit);
}
#endif

int main(void) {
#ifdef __EMSCRIPTEN_PTHREADS__
  pthread_t t;
  assert(pthread_create(&t, NULL, pthread_entry, NULL) == 0);
  assert(pthread_join(t, NULL) == 0);
  printf("done\n");
#else
  emscripten_wasm_worker_t w = emscripten_malloc_wasm_worker(4096);
  emscripten_wasm_worker_post_function_v(w, wasm_worker_entry);
  emscripten_exit_with_live_runtime();
#endif
  return 0;
}
