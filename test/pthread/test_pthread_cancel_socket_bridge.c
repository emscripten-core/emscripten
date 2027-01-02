// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

// recv and accept are cancellation points, also with -sPROXY_POSIX_SOCKETS.
// There is no bridge server here, so without the cancel they never return.

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/socket.h>

#include <emscripten/threading.h>

_Atomic int running;

void* do_recv(void* arg) {
  char buf[4];
  running = 1;
  recv(3, buf, sizeof(buf), 0);
  assert(false && "recv should have been canceled!");
  return NULL;
}

void* do_accept(void* arg) {
  running = 1;
  accept(3, NULL, NULL);
  assert(false && "accept should have been canceled!");
  return NULL;
}

void cancel_blocked(const char* name, void* (*func)(void*)) {
  pthread_t thread;
  void* res;
  running = 0;
  pthread_create(&thread, NULL, func, NULL);
  while (!running) {
  }
  // Give the thread time to block.
  emscripten_thread_sleep(50);
  pthread_cancel(thread);
  pthread_join(thread, &res);
  assert(res == PTHREAD_CANCELED);
  printf("%s canceled\n", name);
}

int main() {
  cancel_blocked("recv", do_recv);
  cancel_blocked("accept", do_accept);
  printf("done\n");
  return 0;
}
