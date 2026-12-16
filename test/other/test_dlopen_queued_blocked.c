#include <assert.h>
#include <dlfcn.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

sem_t main_loaded;
atomic_bool worker_waiting;
atomic_int loaded;

void onerror(void* arg) {
  printf("error: %s\n", dlerror());
  abort();
}

void loaded_on_main(void* arg, void* handle) {
  int* bar = dlsym(handle, "bar");
  assert(bar && *bar == 42);
  sem_post(&main_loaded);
  loaded++;
}

void loaded_on_worker(void* arg, void* handle) {
  int* foo = dlsym(handle, "foo");
  assert(foo && *foo == 42);
  loaded++;
#ifdef IN_CALLBACK
  worker_waiting = true;
  // Main's load must not wait for this callback to return.
  sem_wait(&main_loaded);
#endif
}

void* worker(void* arg) {
  emscripten_dlopen("libside.so", RTLD_NOW, NULL, loaded_on_worker, onerror);
#ifndef IN_CALLBACK
  worker_waiting = true;
  // The request above must not keep main's load from starting.
  sem_wait(&main_loaded);
#endif
  return NULL;
}

void wait_for_loads(void* arg) {
  if (loaded < 2) {
    emscripten_set_timeout(wait_for_loads, 1, NULL);
    return;
  }
  puts("done");
  exit(0);
}

void load_on_main(void* arg) {
  if (!worker_waiting) {
    emscripten_set_timeout(load_on_main, 1, NULL);
    return;
  }
  emscripten_dlopen("libother.so", RTLD_NOW, NULL, loaded_on_main, onerror);
  wait_for_loads(NULL);
}

int main(void) {
  sem_init(&main_loaded, 0, 0);
  pthread_t thread;
  assert(pthread_create(&thread, NULL, worker, NULL) == 0);
  pthread_detach(thread);
  load_on_main(NULL);
  return 0;
}
