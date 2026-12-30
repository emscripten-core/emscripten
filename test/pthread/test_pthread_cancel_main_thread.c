// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

// Cancel the main thread while it waits in `pthread_cond_wait` and at that
// moment runs proxied work that is blocked on a mutex. The mutex isn't a
// cancellation point, so the cancel has to take effect in `pthread_cond_wait`.

#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include <emscripten/proxying.h>
#include <emscripten/threading.h>

pthread_mutex_t work_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t cond_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
_Atomic bool work_running = false;
_Atomic bool work_finished = false;

void work(void* arg) {
  work_running = true;
  pthread_mutex_lock(&work_mutex);
  work_finished = true;
  pthread_mutex_unlock(&work_mutex);
}

void* cancel_main_thread(void* arg) {
  pthread_t main_thread = emscripten_main_runtime_thread_id();
  pthread_mutex_lock(&work_mutex);
  emscripten_proxy_async(
    emscripten_proxy_get_system_queue(), main_thread, work, NULL);
  while (!work_running) {
  }
  // Give the main thread time to block on `work_mutex`.
  emscripten_thread_sleep(50);
  pthread_cancel(main_thread);
  // Give it time to go back to waiting for `work_mutex`.
  emscripten_thread_sleep(50);
  pthread_mutex_unlock(&work_mutex);
  return NULL;
}

void on_cancel(void* arg) {
  assert(work_finished);
  printf("done\n");
  exit(0);
}

int main() {
  pthread_t thread;
  pthread_create(&thread, NULL, cancel_main_thread, NULL);
  pthread_mutex_lock(&cond_mutex);
  pthread_cleanup_push(on_cancel, NULL);
  while (1) {
    pthread_cond_wait(&cond, &cond_mutex);
  }
  pthread_cleanup_pop(0);
}
