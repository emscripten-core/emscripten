// Tests that a main loop that a thread set up before calling pthread_exit()
// does not keep running inside a later thread that reuses the same pooled
// Worker, and that the later thread can set up its own main loop.
//
// Build with -sPTHREAD_POOL_SIZE=1 so that both threads run on the same Worker.

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <emscripten/emscripten.h>

static _Atomic int stale_frames;
static _Atomic int own_frames;

static void stale_loop() {
  stale_frames++;
}

static void* first(void* arg) {
  emscripten_set_main_loop(stale_loop, 20, false);
  pthread_exit(NULL);
}

static void own_loop() {
  if (++own_frames == 10) {
    emscripten_cancel_main_loop();
    pthread_exit(NULL);
  }
}

static void* second(void* arg) {
  emscripten_set_main_loop(own_loop, 20, false);
  return NULL;
}

int main() {
  pthread_t t;
  pthread_create(&t, NULL, first, NULL);
  pthread_join(t, NULL);
  pthread_create(&t, NULL, second, NULL);
  pthread_join(t, NULL);

  printf("stale_frames=%d own_frames=%d\n", stale_frames, own_frames);
  int ret = (stale_frames ? 1 : 0) | (own_frames == 10 ? 0 : 2);
  emscripten_force_exit(ret);
  return ret;
}
