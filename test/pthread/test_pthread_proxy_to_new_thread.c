// A pthread proxies work to a pthread that it has just created. The new thread
// has not yet registered its Atomics.waitAsync mailbox waiter, so the
// notification is sent with postMessage(), which pthreads route through the
// main thread. Once the new thread is running and back in its event loop, the
// proxied task should run, whether or not the main thread is blocked.
// With WAIT_FOR_START, the work is only proxied after the new thread has
// started. That only uses postMessage() when Atomics.waitAsync is unavailable.

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/proxying.h>

#include "watchdog.h"

#define NUM_THREADS 8

_Atomic int tasks_run;
_Atomic int failures;
_Atomic int done;
_Atomic int started;

void* idle_thread(void* arg) {
  started++;
  // Keep the thread alive in its event loop so it can receive proxied work.
  emscripten_runtime_keepalive_push();
  return NULL;
}

void task(void* arg) {
  tasks_run++;
}

void* proxier_thread(void* arg) {
  for (int i = 0; i < NUM_THREADS; ++i) {
    pthread_t t;
    pthread_create(&t, NULL, idle_thread, NULL);
    pthread_detach(t);
#if WAIT_FOR_START
    while (started <= i) usleep(1000);
#endif
    int before = tasks_run;
    emscripten_proxy_async(emscripten_proxy_get_system_queue(), t, task, NULL);
    for (int ms = 0; ms < 500 && tasks_run == before; ++ms) usleep(1000);
    if (tasks_run == before) {
      printf("task proxied to new thread %d never ran\n", i);
      failures++;
    }
  }
  done = 1;
  return NULL;
}

void check(void* arg) {
  if (!done) return;
  watchdog_disarm();
  printf("failures: %d\n", failures);
  emscripten_force_exit(failures);
}

int main() {
  watchdog_start(10000);
  pthread_t t;
  pthread_create(&t, NULL, proxier_thread, NULL);
#if BLOCK_MAIN
  pthread_join(t, NULL);
  check(NULL);
#else
  pthread_detach(t);
  emscripten_set_interval(check, 100, NULL);
  emscripten_exit_with_live_runtime();
#endif
}
