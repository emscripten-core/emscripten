#include <assert.h>
#include <dlfcn.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/promise.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

void unexpected_success(void* arg, void* handle) { abort(); }

void unexpected_error(void* arg) { abort(); }

#ifdef MAIN_THREAD

void loaded(void* arg, void* handle) {
  int* foo = dlsym(handle, "foo");
  assert(foo && *foo == 42);
  puts("done");
}

int main(void) {
  // The runtime outlives pthread_exit on the main thread, and so does the load.
  emscripten_dlopen("libside.so", RTLD_NOW, NULL, loaded, unexpected_error);
  pthread_exit(NULL);
}

#else

void* queue_and_exit(void* arg) {
  emscripten_dlopen(NULL, RTLD_NOW, NULL, unexpected_success, unexpected_error);
  emscripten_dlopen(
    "libside.so", RTLD_NOW, NULL, unexpected_success, unexpected_error);
  emscripten_promise_destroy(emscripten_dlopen_promise(NULL, RTLD_NOW));
  pthread_exit(NULL);
}

void* idle(void* arg) {
  emscripten_exit_with_live_runtime();
  return NULL;
}

void done(void* arg) {
  puts("done");
  exit(0);
}

int main(void) {
  pthread_t thread;
  assert(pthread_create(&thread, NULL, queue_and_exit, NULL) == 0);
  assert(pthread_join(thread, NULL) == 0);
  // The worker now runs another thread while the dropped requests would fire.
  assert(pthread_create(&thread, NULL, idle, NULL) == 0);
  emscripten_set_timeout(done, 100, NULL);
  return 0;
}

#endif
