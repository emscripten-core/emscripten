/*
 * Copyright 2026 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 *
 * emscripten_dns_lookup_promise(): the promise variant of getaddrinfo(). Numeric addresses and errors complete at
 * once; a hostname completes after a real node:dns lookup under
 * -sNODERAWSOCKETS (or at once with a fake address without it). Either way
 * the result is delivered after the call returns, from any stack, including
 * the main thread of a plain build where getaddrinfo() itself returns
 * EAI_AGAIN.
 */

#include <arpa/inet.h>
#include <assert.h>
#include <emscripten.h>
#include <emscripten/promise.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int stage;
int returned;
char long_host[260];

struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM };
struct addrinfo h4 = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };

void check_v4(struct addrinfo* res, const char* addr) {
  int n = 0;
  for (struct addrinfo* ai = res; ai; ai = ai->ai_next) {
    assert(ai->ai_socktype == SOCK_STREAM);
    assert(ai->ai_protocol == IPPROTO_TCP);
    assert(ai->ai_family == AF_INET);
    struct sockaddr_in* sin = (struct sockaddr_in*)ai->ai_addr;
    assert(ai->ai_addrlen == sizeof(*sin));
    assert(ntohs(sin->sin_port) == 80);
    if (!addr || sin->sin_addr.s_addr == inet_addr(addr)) n++;
  }
  assert(n >= 1);
}

void check_localhost(struct addrinfo* res) {
#ifdef REAL_DNS
  check_v4(res, "127.0.0.1");
#else
  check_v4(res, NULL);
#endif
  freeaddrinfo(res);
}

em_promise_result_t fail(void** result, void* data, void* value) {
  assert(0 && "lookup promise rejected");
}

void lookup(const char* name, const char* service, struct addrinfo* hints,
            em_promise_callback_t on_fulfilled) {
  em_promise_t p = emscripten_dns_lookup_promise(name, service, hints);
  em_promise_t next = emscripten_promise_then(p, on_fulfilled, fail, NULL);
  emscripten_promise_destroy(p);
  emscripten_promise_destroy(next);
}

em_promise_result_t on_host(void** result, void* data, void* value) {
  assert(stage++ == 4);
  assert((uintptr_t)value <= (uintptr_t)-4096 && value != NULL);
  check_localhost(value);
  printf("done\n");
#ifdef __EMSCRIPTEN_PTHREADS__
  exit(0);
#endif
  return EM_PROMISE_FULFILL;
}

em_promise_result_t on_invalid(void** result, void* data, void* value) {
  assert(stage++ == 3);
  assert((intptr_t)value == EAI_NONAME);

  // A hostname: pending until node:dns answers.
  lookup("localhost", "80", &h4, on_host);
#if defined(REAL_DNS) && !defined(__EMSCRIPTEN_PTHREADS__)
  // Where the stack cannot wait, the synchronous form says so.
  struct addrinfo* res;
  assert(getaddrinfo("localhost", "80", &h4, &res) == EAI_AGAIN);
#endif
  return EM_PROMISE_FULFILL;
}

em_promise_result_t on_empty(void** result, void* data, void* value) {
  assert(stage++ == 2);
  assert((intptr_t)value == EAI_NONAME);

  // Over-long and invalid hostnames also resolve to EAI_NONAME.
  lookup(long_host, NULL, &hints, on_invalid);
  return EM_PROMISE_FULFILL;
}

em_promise_result_t on_error(void** result, void* data, void* value) {
  assert(stage++ == 1);
  assert((intptr_t)value == EAI_SERVICE);

  // An empty hostname resolves to EAI_NONAME rather than rejecting.
  lookup("", NULL, &hints, on_empty);
  return EM_PROMISE_FULFILL;
}

em_promise_result_t on_numeric(void** result, void* data, void* value) {
  // A synchronous completion is still delivered after the return.
  assert(stage++ == 0);
  assert(returned);
  struct addrinfo* res = value;
  check_v4(res, "10.9.8.7");
  assert(!res->ai_next);
  freeaddrinfo(res);

  // An error, as the (negative) EAI_* code.
  lookup("10.9.8.7", "http", &hints, on_error);
  return EM_PROMISE_FULFILL;
}

int main() {
  memset(long_host, 'a', sizeof(long_host) - 1);
  // The synchronous form completes for a numeric address and an error.
  struct addrinfo* res = NULL;
  assert(getaddrinfo("10.9.8.7", "80", &hints, &res) == 0);
  check_v4(res, "10.9.8.7");
  freeaddrinfo(res);
  assert(getaddrinfo("10.9.8.7", "http", &hints, &res) == EAI_SERVICE);
  assert(getaddrinfo("", NULL, &hints, &res) == EAI_NONAME);
  assert(getaddrinfo("", "80", &hints, &res) == EAI_NONAME);
  assert(getaddrinfo(long_host, NULL, &hints, &res) == EAI_NONAME);

  lookup("10.9.8.7", "80", &hints, on_numeric);
  returned = 1;
  return 0;
}
