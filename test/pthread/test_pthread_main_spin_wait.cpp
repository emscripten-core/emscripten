// Tests that the main browser thread can spin-wait, using the ways portable
// code commonly does, on a thread that needs to proxy work to it (here: a
// printf, whose write is proxied to the main thread) before it can make
// progress.
//
// -DKIND selects how the main thread waits:
//   0 = sched_yield() loop
//   1 = pthread_spin_lock()
//   2 = emscripten_lock_busyspin_waitinf_acquire()
//   3 = std::this_thread::yield() loop
//   4 = std::atomic<int>::wait()
//   5 = control: emscripten_main_thread_process_queued_calls() loop

#include <atomic>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <thread>
#include <emscripten/emscripten.h>
#include <emscripten/threading.h>
#include "watchdog.h"

#ifndef KIND
#define KIND 0
#endif

static std::atomic<int> flag;
static pthread_spinlock_t spin;
static emscripten_lock_t lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;
static std::atomic<int> thread_has_lock;

static void* worker(void*) {
#if KIND == 1
  pthread_spin_lock(&spin);
  thread_has_lock = 1;
#elif KIND == 2
  emscripten_lock_busyspin_waitinf_acquire(&lock);
  thread_has_lock = 1;
#endif
  printf("hello from thread\n");
  fflush(stdout);
#if KIND == 1
  pthread_spin_unlock(&spin);
#elif KIND == 2
  emscripten_lock_release(&lock);
#endif
  flag = 1;
  flag.notify_all();
  return NULL;
}

int main() {
  pthread_spin_init(&spin, 0);
  watchdog_start(10000);
  pthread_t t;
  pthread_create(&t, NULL, worker, NULL);
#if KIND == 0
  while (!flag) sched_yield();
#elif KIND == 1
  while (!thread_has_lock) emscripten_main_thread_process_queued_calls();
  pthread_spin_lock(&spin);
  pthread_spin_unlock(&spin);
#elif KIND == 2
  while (!thread_has_lock) emscripten_main_thread_process_queued_calls();
  emscripten_lock_busyspin_waitinf_acquire(&lock);
  emscripten_lock_release(&lock);
#elif KIND == 3
  while (!flag) std::this_thread::yield();
#elif KIND == 4
  flag.wait(0);
#else
  while (!flag) emscripten_main_thread_process_queued_calls();
#endif
  watchdog_disarm();
  pthread_join(t, NULL);
  printf("done\n");
  return 0;
}
