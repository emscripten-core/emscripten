#include "pthread_impl.h"
#include <errno.h>
#ifdef __EMSCRIPTEN__
#include "threading_internal.h"
#endif

int pthread_spin_lock(pthread_spinlock_t *s)
{
#ifdef __EMSCRIPTEN__
	// Like sched_yield, process work proxied to this thread while spinning
	// (most importantly on the main thread). Otherwise, the main thread would
	// deadlock spinning on a lock held by a thread that waits for proxied
	// work (e.g. a printf) to complete.
	while (*(_Atomic int *)s || a_cas((_Atomic int *)s, 0, EBUSY)) _emscripten_yield(0);
#else
	while (*(_Atomic int *)s || a_cas((_Atomic int *)s, 0, EBUSY)) a_spin();
#endif
	return 0;
}
