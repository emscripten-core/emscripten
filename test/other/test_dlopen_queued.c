#include <assert.h>
#include <dlfcn.h>
#include <emscripten/emscripten.h>
#include <emscripten/promise.h>
#include <stdio.h>
#include <string.h>

void onsuccess(void* name, void* handle) {
  int (*fn)(void) = dlsym(handle, name);
  assert(fn && fn() == 42);
  printf("loaded %s\n", (char*)name);
}

void onerror(void* name) {
  assert(dlerror());
  printf("failed %s\n", (char*)name);
}

em_promise_result_t onfulfilled(void** result, void* name, void* handle) {
  onsuccess(name, handle);
  return EM_PROMISE_FULFILL;
}

int main(void) {
  // Both libraries need libdep.so, so loading them at the same time would fail.
  char path[] = "liba.so";
  emscripten_dlopen(path, RTLD_NOW, "a", onsuccess, onerror);
  path[3] = 'b';
  em_promise_t b = emscripten_dlopen_promise(path, RTLD_NOW);
  emscripten_promise_destroy(
    emscripten_promise_then(b, onfulfilled, NULL, "b"));
  emscripten_promise_destroy(b);
  emscripten_dlopen("missing.so", RTLD_NOW, "missing", onsuccess, onerror);
  // locateFile throws for this one.
  emscripten_dlopen("throws.so", RTLD_NOW, "throws", onsuccess, onerror);
  path[3] = 'a';
  emscripten_dlopen(path, RTLD_NOW, "a", onsuccess, onerror);
  memset(path, 0, sizeof path);
  return 0;
}
