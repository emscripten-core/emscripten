#include <assert.h>
#include <emscripten/threading.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

// Tests emscripten_lock_async_acquire() and emscripten_semaphore_async_acquire()
// under pthreads, including cross-thread wakeups and runtime keepalive on both
// pthread workers and the main thread (with -sEXIT_RUNTIME=1).

emscripten_lock_t lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;
emscripten_semaphore_t sem = EMSCRIPTEN_SEMAPHORE_T_STATIC_INITIALIZER(0);

_Atomic uint32_t worker_scheduled = 0;
_Atomic uint32_t worker_acquired = 0;
_Atomic uint32_t main_sem_done = 0;

pthread_t sem_thread;

void on_worker_lock(volatile void* addr, uint32_t val, ATOMICS_WAIT_RESULT_T res, void* user_data) {
  assert(addr == &lock);
  assert(val == 0);
  assert(res == ATOMICS_WAIT_OK);
  assert(user_data == (void*)123);
  worker_acquired = 1;
  emscripten_lock_release(&lock);
  // Returning without calling emscripten_exit_with_live_runtime() tests that
  // the popped keepalive lets the pthread exit cleanly for pthread_join().
}

void* lock_waiter_thread(void* arg) {
  emscripten_lock_async_acquire(&lock, on_worker_lock, (void*)123, 60000);
  worker_scheduled = 1;
  // Return directly to verify runtimeKeepalivePush() keeps this pthread alive
  // until on_worker_lock completes.
  return NULL;
}

void* sem_releaser_thread(void* arg) {
  emscripten_thread_sleep(20);
  emscripten_semaphore_release(&sem, 1);
  emscripten_thread_sleep(20);
  emscripten_semaphore_release(&sem, 1);

  while (!main_sem_done) {
    emscripten_atomic_wait_u32(&main_sem_done, 0, ATOMICS_WAIT_DURATION_INFINITE);
  }
  return NULL;
}

void on_main_sem(volatile void* addr, uint32_t val, ATOMICS_WAIT_RESULT_T res, void* user_data) {
  assert(addr == &sem);
  assert(val == 2);
  assert(res == ATOMICS_WAIT_OK);
  assert(user_data == (void*)456);
  assert(sem == 0);

  main_sem_done = 1;
  emscripten_atomic_notify(&main_sem_done, 1);
  assert(pthread_join(sem_thread, NULL) == 0);
  printf("done\n");
}

int main(void) {
  // 1. Pthread worker async-acquires a lock held by the main thread.
  assert(emscripten_lock_try_acquire(&lock));
  pthread_t lock_thread;
  assert(pthread_create(&lock_thread, NULL, lock_waiter_thread, NULL) == 0);
  while (!worker_scheduled) {
    emscripten_thread_sleep(10);
  }
  emscripten_thread_sleep(20);
  emscripten_lock_release(&lock);
  assert(pthread_join(lock_thread, NULL) == 0);
  assert(worker_acquired == 1);

  // 2. Main thread async-acquires a semaphore released by a pthread worker,
  // returning from main() with -sEXIT_RUNTIME=1.
  emscripten_semaphore_async_acquire(&sem, 2, on_main_sem, (void*)456, 60000);
  assert(pthread_create(&sem_thread, NULL, sem_releaser_thread, NULL) == 0);
  return 0;
}
