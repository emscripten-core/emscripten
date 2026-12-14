// Copyright 2019 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <assert.h>
#include <emscripten/console.h>
#include <emscripten/threading.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

// Cap the number of threads so that machines with a very large number of cores
// do not spawn hundreds of Workers.
#define MAX_THREADS 32

struct Test {
  int threadId;
};

void* ThreadMain(void* arg) {
  struct Test* t = arg;
  emscripten_outf("Thread %d finished, exit()ing", t->threadId);
  pthread_exit(0);
}

void RunTest(int test) {
  int num_cores = emscripten_num_logical_cores();
  assert(num_cores > 0);
  assert(sysconf(_SC_NPROCESSORS_ONLN) == num_cores);
  int num_threads = num_cores > MAX_THREADS ? MAX_THREADS : num_cores;

  emscripten_outf("Main: Test %d starting, with num cores: %d", test, num_threads);

  struct Test t[num_threads];
  pthread_t thread[num_threads];

  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 4*1024);

  emscripten_outf("Main thread has thread ID %ld", (long)pthread_self());
  assert(pthread_self() != 0);

  emscripten_outf("Main: Starting test %d", test);

  for (int i = 0; i < num_threads; ++i) {
    t[i].threadId = i;
    int rc = pthread_create(&thread[i], &attr, ThreadMain, &t[i]);
    assert(rc == 0);
  }

  pthread_attr_destroy(&attr);

  for (int i = 0; i < num_threads; ++i) {
    void* status = &t[i];
    int rc = pthread_join(thread[i], &status);
    assert(rc == 0);
    assert(status == NULL);
  }

  emscripten_outf("Main: Test %d finished", test);
}

int main() {
  // Do a bunch of joins, verifying the Worker pool works.
  for (int i = 0; i < 7; ++i) {
    RunTest(i);
  }

  printf("Main: Test successfully finished.\n");
  return 0;
}
