#include <assert.h>
#include <dlfcn.h>
#include <emscripten/emscripten.h>
#include <stdio.h>
#include <stdlib.h>

void onsuccess(void* arg, void* handle) {
  int* foo = dlsym(handle, "foo");
  assert(foo && *foo == 42);
  puts("done");
}

void onerror_again(void* arg) {
  printf("error: %s\n", dlerror());
  abort();
}

void onerror(void* arg) {
  // The library exists now, so the same path has to load.
  rename("/tmp.so", "/libside.so");
  emscripten_dlopen("/libside.so", RTLD_NOW, NULL, onsuccess, onerror_again);
}

int main(void) {
  assert(!dlopen("/missing.so", RTLD_NOW));
  assert(!dlopen("/missing.so", RTLD_NOW));
  emscripten_dlopen("/libside.so", RTLD_NOW, NULL, onsuccess, onerror);
  return 0;
}
