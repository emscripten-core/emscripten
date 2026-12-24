// A pthread registers a click callback to be run on itself, and then exits
// without unregistering it. A later click must not crash the program.

#include <emscripten/em_asm.h>
#include <emscripten/emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/html5.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>

bool on_click(int eventType, const EmscriptenMouseEvent* e, void* userData) {
  return true;
}

void* event_thread(void* arg) {
  emscripten_set_click_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, NULL, true, on_click);
  return NULL;
}

void finish(void* arg) {
  emscripten_force_exit(0);
}

int main() {
  pthread_t t;
  pthread_create(&t, NULL, event_thread, NULL);
  pthread_join(t, NULL);
  EM_ASM(window.dispatchEvent(new MouseEvent('click')));
  emscripten_async_call(finish, NULL, 100);
  emscripten_exit_with_live_runtime();
}
