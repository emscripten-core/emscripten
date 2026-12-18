#include <assert.h>
#include <stdio.h>
#include <emscripten.h>

int foo() {
  return 42;
}

int deferred_can_suspend() {
  return emscripten_can_suspend();
}

// Kept in the primary module, as main calls it before the profile is taken.
EMSCRIPTEN_KEEPALIVE void load_deferred(int load) {
  // A resume leaves the flag set for when the placeholder import is called.
  if (load > 1) {
    emscripten_sleep(0);
  }
  if (load) {
    // The placeholder import enters the deferred function from JS.
    assert(!deferred_can_suspend());
    assert(emscripten_can_suspend());
    assert(deferred_can_suspend());
  }
}

EMSCRIPTEN_KEEPALIVE void say_hello() {
  printf("Hello! answer: %d\n", foo());

  void* ptr = malloc(10);
  if (ptr == NULL) {
    return;
  }
  
  free(ptr);
  ptr = NULL;
}

int main() {
  load_deferred(0);
  return 0;
}
