#include <assert.h>
#include <emscripten/threading.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __EMSCRIPTEN_PTHREADS__
#include <pthread.h>
#else
#include <emscripten/emscripten.h>
#include <emscripten/wasm_worker.h>
#endif

// Tests emscripten_lock_wait_acquire() timeouts alongside a sleeping waiter so
// timed-out attempts do not disrupt EM_LOCK_CONTENDED wakeup handoff.

emscripten_lock_t lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;

_Atomic uint32_t sleeper_ready = 0;
_Atomic uint32_t timeout_checked = 0;
_Atomic uint32_t sleeper_done = 0;
_Atomic uint32_t timeout_done = 0;
_Atomic uint32_t in_cs = 0;
int protected_counter = 0;

void sleep_ms(int ms) {
  uint32_t zero = 0;
  emscripten_atomic_wait_u32(&zero, 0, (int64_t)ms * 1000000ll);
}

void wait_until_ge(_Atomic uint32_t* addr, uint32_t target) {
  uint32_t v = emscripten_atomic_load_u32(addr);
  while (v < target) {
    emscripten_atomic_wait_u32(addr, v, ATOMICS_WAIT_DURATION_INFINITE);
    v = emscripten_atomic_load_u32(addr);
  }
}

void enter_cs(void) {
  assert(emscripten_atomic_exchange_u32(&in_cs, 1) == 0);
  protected_counter++;
  assert(emscripten_atomic_exchange_u32(&in_cs, 0) == 1);
}

#ifndef __EMSCRIPTEN_PTHREADS__
void do_exit(void) {
  assert(protected_counter == 2);
  emscripten_terminate_all_wasm_workers();
  printf("done\n");
  emscripten_force_exit(0);
}
#endif

void sleeper_fn(void) {
  emscripten_atomic_store_u32(&sleeper_ready, 1);
  emscripten_atomic_notify(&sleeper_ready, EMSCRIPTEN_NOTIFY_ALL_WAITERS);

  emscripten_lock_waitinf_acquire(&lock);
  enter_cs();
  emscripten_lock_release(&lock);

  emscripten_atomic_store_u32(&sleeper_done, 1);
  emscripten_atomic_notify(&sleeper_done, 1);
}

void timeout_fn(void) {
  wait_until_ge(&sleeper_ready, 1);
  assert(!emscripten_lock_wait_acquire(&lock, 0));
  assert(!emscripten_lock_wait_acquire(&lock, 15 * 1000000ll));

  emscripten_atomic_store_u32(&timeout_checked, 1);
  emscripten_atomic_notify(&timeout_checked, 1);

  assert(emscripten_lock_wait_acquire(&lock, 10000 * 1000000ll));
  enter_cs();
  emscripten_lock_release(&lock);

  emscripten_atomic_store_u32(&timeout_done, 1);
  emscripten_atomic_notify(&timeout_done, 1);
}

void controller_fn(void) {
  wait_until_ge(&sleeper_ready, 1);
  wait_until_ge(&timeout_checked, 1);
  sleep_ms(20);
  emscripten_lock_release(&lock);

  wait_until_ge(&sleeper_done, 1);
  wait_until_ge(&timeout_done, 1);
  assert(protected_counter == 2);

#ifndef __EMSCRIPTEN_PTHREADS__
  emscripten_wasm_worker_post_function_v(EMSCRIPTEN_WASM_WORKER_ID_PARENT, do_exit);
#endif
}

#ifdef __EMSCRIPTEN_PTHREADS__
void* pthread_entry(void* arg) {
  void (*fn)(void) = (void (*)(void))arg;
  fn();
  return NULL;
}
#endif

int main(void) {
  assert(emscripten_lock_try_acquire(&lock));

  void (*funcs[])(void) = {
    sleeper_fn,
    timeout_fn,
    controller_fn,
  };
  const int num_threads = sizeof(funcs) / sizeof(funcs[0]);

#ifdef __EMSCRIPTEN_PTHREADS__
  pthread_t threads[num_threads];
  for (int i = 0; i < num_threads; i++) {
    assert(pthread_create(&threads[i], NULL, pthread_entry, (void*)funcs[i]) == 0);
  }
  for (int i = 0; i < num_threads; i++) {
    assert(pthread_join(threads[i], NULL) == 0);
  }
  assert(protected_counter == 2);
  printf("done\n");
#else
  for (int i = 0; i < num_threads; i++) {
    emscripten_wasm_worker_t w = emscripten_malloc_wasm_worker(4096);
    emscripten_wasm_worker_post_function_v(w, funcs[i]);
  }
  emscripten_exit_with_live_runtime();
#endif
  return 0;
}
