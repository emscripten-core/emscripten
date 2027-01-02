// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

// Test that a thread that is blocked in a cancellation point ends when it is
// canceled.

#include <assert.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

#include <emscripten/threading.h>

pthread_mutex_t mutex;
pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
sem_t sem;
_Atomic bool running;
_Atomic bool finish_joinee = false;

void unlock_mutex(void* arg) {
  // Only succeeds if this thread holds the mutex.
  int rc = pthread_mutex_unlock(&mutex);
  assert(rc == 0);
}

void* in_cond_wait(void* arg) {
  pthread_mutex_lock(&mutex);
  pthread_cleanup_push(unlock_mutex, NULL);
  running = true;
  while (1) {
    pthread_cond_wait(&cond, &mutex);
  }
  pthread_cleanup_pop(0);
}

void* in_sem_wait(void* arg) {
  running = true;
  sem_wait(&sem);
  return NULL;
}

void* joinee(void* arg) {
  while (!finish_joinee) {
  }
  return NULL;
}

void* in_join(void* arg) {
  running = true;
  pthread_join(*(pthread_t*)arg, NULL);
  return NULL;
}

void* in_sleep(void* arg) {
  running = true;
  sleep(1000);
  return NULL;
}

void test_cancel(const char* name, void* (*func)(void*), void* arg) {
  printf("%s\n", name);
  running = false;
  pthread_t thread;
  pthread_create(&thread, NULL, func, arg);
  while (!running) {
  }
  // Give the thread time to block.
  emscripten_thread_sleep(50);
  pthread_cancel(thread);
  void* res;
  pthread_join(thread, &res);
  assert(res == PTHREAD_CANCELED);
}

int main() {
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK);
  pthread_mutex_init(&mutex, &attr);
  sem_init(&sem, 0, 0);

  test_cancel("pthread_cond_wait", in_cond_wait, NULL);
  test_cancel("sem_wait", in_sem_wait, NULL);
  test_cancel("sleep", in_sleep, NULL);

  pthread_t thread;
  pthread_create(&thread, NULL, joinee, NULL);
  test_cancel("pthread_join", in_join, &thread);
  finish_joinee = true;
  pthread_join(thread, NULL);

  printf("done\n");
  return 0;
}
