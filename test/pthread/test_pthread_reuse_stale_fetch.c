// Tests that the completion callback of an async emscripten_fetch() that a
// thread left in flight when it called pthread_exit() does not run later,
// either on the idle pooled Worker or inside an unrelated thread that reuses
// it.
//
// Build with -sPTHREAD_POOL_SIZE=1 so that both threads run on the same Worker.

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/fetch.h>

static _Atomic int stale_fired;
static _Atomic int own_fired;

static void stale_cb(emscripten_fetch_t* fetch) {
  stale_fired++;
  printf("fetch callback of an exited thread ran on thread %p\n", (void*)pthread_self());
}

static void* first(void* arg) {
  emscripten_fetch_attr_t attr;
  emscripten_fetch_attr_init(&attr);
  strcpy(attr.requestMethod, "GET");
  attr.attributes = EMSCRIPTEN_FETCH_LOAD_TO_MEMORY;
  attr.onsuccess = stale_cb;
  attr.onerror = stale_cb;
  emscripten_fetch(&attr, "test.js");
  pthread_exit(NULL);
}

static void own_cb(void* arg) {
  own_fired = 1;
}

static void* second(void* arg) {
  emscripten_set_timeout(own_cb, 1000, NULL);
  return NULL;
}

int main() {
  pthread_t t;
  pthread_create(&t, NULL, first, NULL);
  pthread_join(t, NULL);
  pthread_create(&t, NULL, second, NULL);
  pthread_join(t, NULL);
  printf("stale_fired=%d own_fired=%d\n", stale_fired, own_fired);
  int ret = (stale_fired ? 1 : 0) | (own_fired ? 0 : 2);
  emscripten_force_exit(ret);
  return ret;
}
