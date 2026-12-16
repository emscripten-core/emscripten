#include <assert.h>
#include <dlfcn.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

atomic_bool in_callback;
atomic_int loaded;

void onerror(void* arg) {
  printf("error: %s\n", dlerror());
  abort();
}

void onsuccess(void* arg, void* handle) {
  int (*fn)(void) = dlsym(handle, arg);
  assert(fn && fn() == 42);
  loaded++;
}

void load_b(void* arg) {
  if (!in_callback) {
    emscripten_set_timeout(load_b, 1, NULL);
    return;
  }
  emscripten_dlopen("libb.so", RTLD_NOW, "b", onsuccess, onerror);
}

void* worker(void* arg) {
  load_b(NULL);
  return NULL;
}

void loaded_a(void* arg, void* handle) {
  in_callback = true;
  // Give the worker time to try to start its load before dlsym runs here.
  double end = emscripten_get_now() + 100;
  while (emscripten_get_now() < end) {
  }
  onsuccess(arg, handle);
}

void wait_for_worker(void* arg) {
  if (loaded < 2) {
    emscripten_set_timeout(wait_for_worker, 1, NULL);
    return;
  }
  puts("done");
  exit(0);
}

int main(void) {
  emscripten_dlopen("liba.so", RTLD_NOW, "a", loaded_a, onerror);
  pthread_t thread;
  assert(pthread_create(&thread, NULL, worker, NULL) == 0);
  pthread_detach(thread);
  wait_for_worker(NULL);
  return 0;
}
