#include <assert.h>
#include <dlfcn.h>
#include <emscripten/emscripten.h>
#include <stdio.h>

void onerror(void* data) {
  assert(!data);
  assert(dlerror());
  puts("failed");
}

void onsuccess(void* data, void* handle) {
  assert(data);
  const char* name = data;
  int (*fn)(void) = dlsym(handle, name);
  assert(fn && fn() == 42);
  printf("loaded %s\n", name);
}

EMSCRIPTEN_KEEPALIVE void onmain(void* data, void* handle) {
  emscripten_dlopen("missing.so", RTLD_NOW, NULL, onsuccess, onerror);
  emscripten_dlopen("missing.so", RTLD_NOW, NULL, onsuccess, onerror);
  emscripten_dlopen("liba.so", RTLD_NOW, "a", onsuccess, onerror);
  // Starting another load in this callback must leave the lock free for dlsym.
  assert(dlsym(handle, "onmain"));
  puts("loaded main");
}

int main(void) {
  char path[] = "liba.so";
  emscripten_dlopen(path, RTLD_NOW, "a", onsuccess, onerror);
  path[3] = 'b';
  emscripten_dlopen(path, RTLD_NOW, "b", onsuccess, onerror);
  path[3] = 'c';
  emscripten_dlopen(NULL, RTLD_NOW, NULL, onmain, onerror);
  return 0;
}
