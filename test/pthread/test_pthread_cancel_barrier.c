// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

// pthread_barrier_wait is not a cancellation point, so a thread that is
// canceled while it waits must stay there until the barrier is released.

#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>

#include <emscripten/threading.h>

pthread_barrier_t barrier;
_Atomic int running = 0;
_Atomic int returned = 0;

void* wait_on_barrier(void* arg) {
  running++;
  pthread_barrier_wait(&barrier);
  returned++;
  pthread_testcancel();
  assert(false && "thread should have been canceled!");
  return NULL;
}

int main() {
  // The first thread to arrive waits in a different place than the others, so
  // cancel two of them.
  pthread_t threads[2];
  pthread_barrier_init(&barrier, NULL, 3);
  for (int i = 0; i < 2; i++) {
    pthread_create(&threads[i], NULL, wait_on_barrier, NULL);
  }
  while (running < 2) {
  }

  for (int i = 0; i < 2; i++) {
    pthread_cancel(threads[i]);
  }
  // Give the threads time to block on the barrier with the cancel pending.
  emscripten_thread_sleep(50);
  assert(returned == 0);
  pthread_barrier_wait(&barrier);

  for (int i = 0; i < 2; i++) {
    void* res;
    pthread_join(threads[i], &res);
    assert(res == PTHREAD_CANCELED);
  }
  assert(returned == 2);
  pthread_barrier_destroy(&barrier);
  printf("done\n");
  return 0;
}
