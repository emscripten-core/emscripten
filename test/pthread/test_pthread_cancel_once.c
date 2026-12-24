// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

// pthread_once is not a cancellation point, so a thread that is canceled while
// it waits for another thread to run the init function must keep waiting.

#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>

#include <emscripten/threading.h>

pthread_once_t once = PTHREAD_ONCE_INIT;
_Atomic bool init_running = false;
_Atomic bool init_may_finish = false;
_Atomic bool waiter_running = false;
_Atomic bool once_returned = false;

void init(void) {
  init_running = true;
  while (!init_may_finish) {
  }
}

void* run_init(void* arg) {
  pthread_once(&once, init);
  return NULL;
}

void* wait_for_init(void* arg) {
  waiter_running = true;
  pthread_once(&once, init);
  once_returned = true;
  pthread_testcancel();
  assert(false && "thread should have been canceled!");
  return NULL;
}

int main() {
  pthread_t runner, waiter;
  pthread_create(&runner, NULL, run_init, NULL);
  while (!init_running) {
  }
  pthread_create(&waiter, NULL, wait_for_init, NULL);
  while (!waiter_running) {
  }

  pthread_cancel(waiter);
  // Give `waiter` time to block in `pthread_once` with the cancel pending.
  emscripten_thread_sleep(50);
  assert(!once_returned);
  init_may_finish = true;

  void* res;
  pthread_join(waiter, &res);
  assert(res == PTHREAD_CANCELED);
  assert(once_returned);
  pthread_join(runner, NULL);
  printf("done\n");
  return 0;
}
