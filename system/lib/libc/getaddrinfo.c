// Emscripten-specific version of musl/src/network/getaddrinfo.c: the
// synchronous call variant of emscripten_dns_lookup (see libcore.js).

#include <netdb.h>
#include <stdint.h>
#include <emscripten/emscripten.h>

int getaddrinfo(const char *restrict host, const char *restrict serv, const struct addrinfo *restrict hint, struct addrinfo **restrict res)
{
	intptr_t r = emscripten_dns_lookup(host, serv, hint);
	// Only [-4095, -1] encodes EAI_* errors. Valid wasm32 pointers at or
	// above 2 GiB also look negative when interpreted as intptr_t.
	if ((uintptr_t)r > (uintptr_t)-4096) return (int)r;
	*res = (struct addrinfo*)r;
	return 0;
}
