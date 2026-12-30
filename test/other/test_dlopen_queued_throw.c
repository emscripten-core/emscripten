#include <dlfcn.h>
#include <emscripten/emscripten.h>
#include <stdio.h>
#include <sys/stat.h>

void onsuccess(void* name, void* handle) { printf("loaded %s\n", (char*)name); }

void onerror(void* name) { printf("failed %s\n", (char*)name); }

int main(void) {
  // Reading a directory throws while the load starts.
  mkdir("/dir", 0777);
  emscripten_dlopen("/dir", RTLD_NOW, "dir", onsuccess, onerror);
  emscripten_dlopen("libside.so", RTLD_NOW, "side", onsuccess, onerror);
  return 0;
}
