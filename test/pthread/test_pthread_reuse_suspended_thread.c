// Tests that a thread that ends while suspended in emscripten_sleep() (ASYNCIFY
// or JSPI) does not later resume, and that a later thread on the same pooled
// Worker can itself sleep and finish normally.
//   -DKIND=0: the main thread pthread_cancel()s the sleeping thread
//   -DKIND=1: a timer callback of the sleeping thread calls pthread_exit()
//
// Build with -sPTHREAD_POOL_SIZE=2: one Worker for the watchdog, and one that
// both threads run on.

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include "watchdog.h"

#ifndef KIND
#define KIND 0
#endif

static _Atomic int first_resumed;
static _Atomic int second_done;

static void exit_now(void* arg) {
  pthread_exit(NULL);
}

static void* first(void* arg) {
#if KIND == 1
  emscripten_set_timeout(exit_now, 50, NULL);
#endif
  emscripten_sleep(300);
  first_resumed = 1;
  printf("first thread resumed after it ended\n");
  return NULL;
}

static void* second(void* arg) {
  emscripten_sleep(100);
  second_done = 1;
  return NULL;
}

static void finish(void* arg) {
  watchdog_disarm();
  printf("first_resumed=%d second_done=%d\n", first_resumed, second_done);
  emscripten_force_exit((first_resumed ? 1 : 0) | (second_done ? 0 : 2));
}

int main() {
  watchdog_start(5000);
  pthread_t t;
  pthread_create(&t, NULL, first, NULL);
#if KIND == 0
  usleep(50 * 1000);
  pthread_cancel(t);
#endif
  pthread_join(t, NULL);
  printf("first thread joined\n");
  pthread_create(&t, NULL, second, NULL);
  pthread_join(t, NULL);
  // Give the first thread's sleep time to (wrongly) wake up, with the main
  // thread's event loop free so that an abort on the Worker gets reported.
  emscripten_set_timeout(finish, 500, NULL);
  emscripten_exit_with_live_runtime();
}
