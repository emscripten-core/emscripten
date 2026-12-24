// A pthread registers a click callback to be run on itself, and then exits
// without unregistering it. A later thread that happens to get the same
// pthread_t must not receive that callback, with the first thread's user data.

#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/html5.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>

static _Atomic int misdelivered;
static _Atomic int second_ready;
static _Atomic int done;
static pthread_t first_id;

static bool on_click(int eventType, const EmscriptenMouseEvent* e, void* userData) {
  misdelivered++;
  printf("click callback of thread %p ran on thread %p\n", userData, (void*)pthread_self());
  return true;
}

static void* first(void* arg) {
  emscripten_set_click_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, (void*)pthread_self(), true, on_click);
  return NULL;
}

static void finish_second(void* arg) {
  done = 1;
}

static void* second(void* arg) {
  second_ready = 1;
  emscripten_set_timeout(finish_second, 500, NULL);
  return NULL;
}

static void check(void* arg) {
  if (!done) {
    emscripten_set_timeout(check, 10, NULL);
    return;
  }
  printf("misdelivered=%d\n", misdelivered);
  emscripten_force_exit(misdelivered ? 1 : 0);
}

static void click(void* arg) {
  if (!second_ready) {
    emscripten_set_timeout(click, 10, NULL);
    return;
  }
  EM_ASM(window.dispatchEvent(new MouseEvent('click')));
  check(NULL);
}

int main() {
  pthread_t t;
  pthread_create(&t, NULL, first, NULL);
  pthread_join(t, NULL);
  first_id = t;
  pthread_create(&t, NULL, second, NULL);
  printf("first=%p second=%p\n", (void*)first_id, (void*)t);
  if (t != first_id) {
    printf("pthread_t was not reused; test is inconclusive\n");
  }
  click(NULL);
  emscripten_exit_with_live_runtime();
}
