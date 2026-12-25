#include <assert.h>
#include <dlfcn.h>
#include <emscripten/eventloop.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

// When a joinable thread exits, it notifies the main thread that it has
// finished, so that dlopen does not wait for it to load the new library. If
// that notification is processed only after the thread has been joined and
// cleaned up, it marks whichever new thread now lives at the same address as
// finished, and dlopen then skips loading the library on that thread.

pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
bool go = false;
int (*side_func_ptr)(void);
pthread_t waiter;

void* exiting_thread(void* arg) {
  return NULL;
}

void* waiting_thread(void* arg) {
  // While blocked, the thread services dlopen synchronization requests.
  pthread_mutex_lock(&mutex);
  while (!go) pthread_cond_wait(&cond, &mutex);
  pthread_mutex_unlock(&mutex);
  return (void*)(intptr_t)side_func_ptr();
}

void load_library(void* arg) {
  void* handle = dlopen("libside.so", RTLD_NOW | RTLD_GLOBAL);
  assert(handle);
  side_func_ptr = dlsym(handle, "side_func");
  assert(side_func_ptr);
  pthread_mutex_lock(&mutex);
  go = true;
  pthread_cond_signal(&cond);
  pthread_mutex_unlock(&mutex);
  void* result;
  assert(pthread_join(waiter, &result) == 0);
  assert((intptr_t)result == 42);
  printf("done\n");
  exit(0);
}

int main() {
  pthread_t t;
  assert(pthread_create(&t, NULL, exiting_thread, NULL) == 0);
  assert(pthread_join(t, NULL) == 0);
  assert(pthread_create(&waiter, NULL, waiting_thread, NULL) == 0);
  // The test relies on the new thread reusing the memory of the joined one.
  assert(pthread_equal(t, waiter));
  // Return to the event loop so that any pending messages from the exited
  // thread are processed before the library is loaded.
  emscripten_set_timeout(load_library, 100, NULL);
  return 0;
}
