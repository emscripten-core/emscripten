// Run as two MODULARIZE instances on the same page (see test_browser.py).
// Each instance's threads print lines and proxy work to their own main thread;
// none of it should reach the other instance.

#include <pthread.h>
#include <stdio.h>
#include <emscripten/em_asm.h>

#define LINES 50

static int id;

static void* thread_main(void* arg) {
  for (int i = 0; i < LINES; ++i) {
    printf("instance %d line %d\n", id, i);
    MAIN_THREAD_EM_ASM(Module['hits'] = (Module['hits'] || 0) + 1);
  }
  return NULL;
}

int main() {
  id = EM_ASM_INT(return Module['instanceId']);
  pthread_t t[2];
  for (int i = 0; i < 2; ++i) pthread_create(&t[i], NULL, thread_main, NULL);
  for (int i = 0; i < 2; ++i) pthread_join(t[i], NULL);
  printf("done %d\n", id);
  return 0;
}
