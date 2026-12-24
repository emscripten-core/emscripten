// Tests dlopen() while some thread is blocked.
//   -DKIND=0: a pthread calls dlopen() while the main thread is blocked in
//             pthread_join() on it.
//   -DKIND=1: a pthread calls dlopen() while the main thread is blocked in
//             pthread_mutex_lock() and another pthread is blocked in
//             pthread_cond_wait().
//   -DKIND=2: the main thread calls dlopen() while a pthread is blocked in
//             pthread_cond_wait() (control).
//   -DKIND=3: a pthread calls dlopen() while the main thread stays responsive
//             (control).

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include "watchdog.h"

#ifndef KIND
#define KIND 0
#endif

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static _Atomic int waiter_ready;
static _Atomic int loaded;

static void do_dlopen() {
  void* handle = dlopen("libside.so", RTLD_NOW);
  if (!handle) {
    printf("dlopen failed: %s\n", dlerror());
    return;
  }
  int (*side_func)() = dlsym(handle, "side_func");
  loaded = side_func && side_func() == 42;
}

static void* waiter(void* arg) {
  pthread_mutex_lock(&mutex);
  waiter_ready = 1;
  while (!loaded) pthread_cond_wait(&cond, &mutex);
  pthread_mutex_unlock(&mutex);
  return NULL;
}

static void* loader(void* arg) {
#if KIND == 1
  pthread_mutex_lock(&mutex);
  pthread_mutex_unlock(&mutex);
  usleep(100 * 1000);
#endif
  do_dlopen();
  pthread_mutex_lock(&mutex);
  pthread_cond_broadcast(&cond);
  pthread_mutex_unlock(&mutex);
  return NULL;
}

static void poll(void* arg) {
  if (!loaded) {
    emscripten_set_timeout(poll, 10, NULL);
    return;
  }
  watchdog_disarm();
  emscripten_force_exit(0);
}

int main() {
  watchdog_start(10000);
  pthread_t w, l;
  pthread_create(&w, NULL, waiter, NULL);
  while (!waiter_ready) usleep(1000);
#if KIND == 3
  pthread_create(&l, NULL, loader, NULL);
  poll(NULL);
  emscripten_exit_with_live_runtime();
#elif KIND == 2
  do_dlopen();
  pthread_mutex_lock(&mutex);
  pthread_cond_broadcast(&cond);
  pthread_mutex_unlock(&mutex);
#else
  pthread_create(&l, NULL, loader, NULL);
#if KIND == 1
  // Block in a mutex for a while, then join.
  usleep(10 * 1000);
  pthread_mutex_lock(&mutex);
  while (!loaded) pthread_cond_wait(&cond, &mutex);
  pthread_mutex_unlock(&mutex);
#endif
  pthread_join(l, NULL);
#endif
  pthread_join(w, NULL);
  watchdog_disarm();
  printf("loaded=%d\n", loaded);
  return loaded ? 0 : 1;
}
