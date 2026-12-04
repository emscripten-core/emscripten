/*
 * Copyright 2026 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

// Cancelling a thread blocked in poll() must not leave it registered on the
// polled pipe: the cancelled thread must exit, and a later write to that pipe
// must not hang.

#include <assert.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

int p[2];

void* poller(void* arg) {
  struct pollfd f = {p[0], POLLIN, 0};
  poll(&f, 1, -1);
  return NULL;
}

int main() {
  assert(pipe(p) == 0);

  pthread_t t;
  assert(pthread_create(&t, NULL, poller, NULL) == 0);
  // Give the poller time to block in poll().
  usleep(200 * 1000);
  assert(pthread_cancel(t) == 0);

  void* ret;
  assert(pthread_join(t, &ret) == 0);
  assert(ret == PTHREAD_CANCELED);

  // Wakes up the pipe's pollers, so this must not touch the cancelled one.
  assert(write(p[1], "x", 1) == 1);

  close(p[0]);
  close(p[1]);
  printf("done\n");
  return 0;
}
