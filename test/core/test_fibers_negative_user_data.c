#include <assert.h>
#include <emscripten/fiber.h>
#include <stdint.h>
#include <stdio.h>

// The user data of a fiber may be a negative intptr_t rather than a pointer.
// The fiber entry function must receive that exact value.

static emscripten_fiber_t main_fiber, fiber;
static char main_asyncify_stack[16384];
static char fiber_stack[16384];
static char fiber_asyncify_stack[16384];

static void entry(void* arg) {
  printf("entry: %ld\n", (long)(intptr_t)arg);
  assert((intptr_t)arg == -8);
  emscripten_fiber_swap(&fiber, &main_fiber);
}

int main() {
  emscripten_fiber_init_from_current_context(&main_fiber, main_asyncify_stack, sizeof(main_asyncify_stack));
  emscripten_fiber_init(&fiber, entry, (void*)(intptr_t)-8, fiber_stack, sizeof(fiber_stack), fiber_asyncify_stack, sizeof(fiber_asyncify_stack));
  emscripten_fiber_swap(&main_fiber, &fiber);
  printf("done\n");
  return 0;
}
