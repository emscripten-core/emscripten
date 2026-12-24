#ifdef __EMSCRIPTEN__
#include <math.h> // for INFINITY
#endif

#include "pthread_impl.h"

void __wait(_Atomic int *addr, _Atomic int *waiters, int val, int priv)
{
	int spins=100;
	if (priv) priv = FUTEX_PRIVATE;
	while (spins-- && (!waiters || !*waiters)) {
		if (*addr==val) a_spin();
		else return;
	}
	if (waiters) a_inc(waiters);
#ifdef __EMSCRIPTEN_PTHREADS__
	/* Unlike SYS_futex, emscripten_futex_wait is a cancellation point. */
	int cs;
	__pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
#endif
	while (*addr==val) {
#ifdef __EMSCRIPTEN__
		emscripten_futex_wait((void*)addr, val, INFINITY);
#else
		__syscall(SYS_futex, addr, FUTEX_WAIT|priv, val, 0) != -ENOSYS
		|| __syscall(SYS_futex, addr, FUTEX_WAIT, val, 0);
#endif
	}
#ifdef __EMSCRIPTEN_PTHREADS__
	__pthread_setcancelstate(cs, 0);
#endif
	if (waiters) a_dec(waiters);
}
