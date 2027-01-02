#include <assert.h>
#include <emscripten/eventloop.h>
#include <stdio.h>

int count = 0;

void last(void* arg) { printf("done\n"); }

void nested(void* arg) {
  assert(arg == (void*)3);
  assert(count == 2);
  count++;
}

void first(void* arg) {
  assert(arg == (void*)1);
  assert(count == 0);
  count++;
  emscripten_queue_microtask(nested, (void*)3);
}

void second(void* arg) {
  assert(arg == (void*)2);
  assert(count == 1);
  count++;
}

void on_timeout(void* arg) {
  // All the microtasks run before the timer, including the nested one.
  assert(count == 3);
  // The timer is done, so this checks that a microtask keeps the runtime alive.
  emscripten_queue_microtask(last, NULL);
}

int main() {
  emscripten_set_timeout(on_timeout, 0, NULL);
  emscripten_queue_microtask(first, (void*)1);
  emscripten_queue_microtask(second, (void*)2);
  // The callbacks never run inside the call.
  assert(count == 0);
  return 0;
}
