// A pthread registers a click callback to be run on itself. It then does
// usleep() while holding a mutex that the callback also takes. Callbacks
// proxied to the thread should only run when the thread returns to its event
// loop, not from inside usleep() in the middle of the thread's critical
// section.

#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/html5.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
_Atomic int registered;
_Atomic int callbacks;
_Atomic int reentrant_callbacks;
_Atomic int done;

bool on_click(int eventType, const EmscriptenMouseEvent* e, void* userData) {
  if (pthread_mutex_trylock(&mutex) == 0) {
    pthread_mutex_unlock(&mutex);
  } else {
    // Only this thread ever locks the mutex, so it is locked by the code that
    // this callback interrupted.
    reentrant_callbacks++;
  }
  callbacks++;
  return true;
}

void* event_thread(void* arg) {
  emscripten_set_click_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, NULL, true, on_click);
  registered = 1;
  for (int i = 0; i < 200; ++i) {
    pthread_mutex_lock(&mutex);
    usleep(1000);
    pthread_mutex_unlock(&mutex);
  }
  done = 1;
  // Stay alive so that the remaining callbacks can run in the event loop.
  emscripten_runtime_keepalive_push();
  return NULL;
}


bool tick(double time, void* arg) {
  static int clicks;
  if (registered && clicks < 50) {
    EM_ASM(window.dispatchEvent(new MouseEvent('click')));
    clicks++;
  }
  if (done) {
    printf("callbacks: %d, reentrant callbacks: %d\n", callbacks, reentrant_callbacks);
    emscripten_force_exit(reentrant_callbacks);
  }
  return true;
}

int main() {
  pthread_t t;
  pthread_create(&t, NULL, event_thread, NULL);
  pthread_detach(t);
  emscripten_set_timeout_loop(tick, 5, NULL);
  emscripten_exit_with_live_runtime();
}
