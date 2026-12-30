#include <assert.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// getaddrinfo() allocates its result list with malloc(), which may return
// memory that held other data, so the pointers in the list must be written
// in full.
int main() {
  // Dirty some heap memory and release it, so that getaddrinfo() reuses it.
  void* p = malloc(4096);
  memset(p, 0xFF, 4096);
  free(p);

  struct addrinfo hints = {0};
  hints.ai_family = AF_INET;
  struct addrinfo* res = NULL;
  int err = getaddrinfo("10.9.8.7", "80", &hints, &res);
  assert(err == 0);
  printf("ai_next: %p\n", res->ai_next);
  assert(res->ai_next == NULL);
  assert(res->ai_canonname == NULL);
  freeaddrinfo(res);
  printf("done\n");
  return 0;
}
