// Copyright 2026 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

// Cancel the main thread while it sleeps, from work that a pthread proxies to
// it. The sleep has to end right away and not only once its time is over.

#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>

#define SLEEP_MS 20000

_Atomic bool sleeping = false;
_Atomic bool work_sent = false;
_Atomic bool canceled = false;
double start;

void work(void* arg) {
  // Wait until the pthread is done with sending this work.
  while (!work_sent) {
  }
  canceled = true;
  pthread_cancel(pthread_self());
}

void* send_work(void* arg) {
  while (!sleeping) {
  }
  // Give the main thread time to start waiting.
  emscripten_thread_sleep(100);
  emscripten_proxy_async(emscripten_proxy_get_system_queue(),
                         emscripten_main_runtime_thread_id(),
                         work,
                         NULL);
  work_sent = true;
  return NULL;
}

void on_cancel(void* arg) {
  assert(canceled);
  assert(emscripten_get_now() - start < SLEEP_MS / 2);
  printf("done\n");
  exit(0);
}

int main() {
  pthread_t thread;
  pthread_create(&thread, NULL, send_work, NULL);
  pthread_cleanup_push(on_cancel, NULL);
  start = emscripten_get_now();
  sleeping = true;
  emscripten_thread_sleep(SLEEP_MS);
  pthread_cleanup_pop(0);
  assert(false && "sleep wasn't canceled");
}
