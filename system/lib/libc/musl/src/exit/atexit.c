#include <stdlib.h>
#include <stdint.h>
#include "libc.h"
#include "lock.h"
#include "fork_impl.h"

#define malloc __libc_malloc
#define calloc __libc_calloc
#define realloc undef
#define free undef

/* Ensure that at least 32 atexit handlers can be registered without malloc */
#define COUNT 32

static struct fl
{
	struct fl *next;
	void (*f[COUNT])(void *);
	void *a[COUNT];
	void *dso[COUNT];
} builtin, *head;

static int finished_atexit;
static int slot;
static _Atomic int lock[1];
_Atomic int *const __atexit_lockptr = lock;

static void run_exit_funcs(void *dso)
{
	struct fl *p = head;
	int i = slot;
	while (p) {
		if (i == 0) {
			p = p->next;
			i = COUNT;
			continue;
		}
		--i;
		if (!p->f[i] || (dso && p->dso[i] != dso)) continue;

		void (*func)(void *) = p->f[i];
		void *arg = p->a[i];
		p->f[i] = 0;
		struct fl *saved_head = head;
		int saved_slot = slot;
		UNLOCK(lock);
		func(arg);
		LOCK(lock);
		/* New registrations must run before older ones. */
		if (head != saved_head || slot != saved_slot) {
			p = head;
			i = slot;
		}
	}
}

void __funcs_on_exit()
{
	LOCK(lock);
	run_exit_funcs(0);
	finished_atexit = 1;
	UNLOCK(lock);
}

void ___cxa_finalize(void *dso)
{
	LOCK(lock);
	run_exit_funcs(dso);
	UNLOCK(lock);
}

int ___cxa_atexit(void (*func)(void *), void *arg, void *dso)
{
	LOCK(lock);

	/* Prevent dtors from registering further atexit
	 * handlers that would never be run. */
	if (finished_atexit) {
		UNLOCK(lock);
		return -1;
	}

	/* Defer initialization of head so it can be in BSS */
	if (!head) head = &builtin;

	/* If the current function list is full, add a new one */
	if (slot==COUNT) {
		struct fl *new_fl = calloc(sizeof(struct fl), 1);
		if (!new_fl) {
			UNLOCK(lock);
			return -1;
		}
		new_fl->next = head;
		head = new_fl;
		slot = 0;
	}

	/* Append function to the list. */
	head->f[slot] = func;
	head->a[slot] = arg;
	head->dso[slot] = dso;
	slot++;

	UNLOCK(lock);
	return 0;
}

static void call(void *p)
{
	((void (*)(void))(uintptr_t)p)();
}

int __atexit(void (*func)(void))
{
	return ___cxa_atexit(call, (void *)(uintptr_t)func, 0);
}

// XXX: EMSCRIPTEN: Use weak aliases here so that we can override these symbols
// in when EXIT_RUNTIME is set to 0.
weak_alias(__atexit, atexit);
weak_alias(___cxa_atexit, __cxa_atexit);
weak_alias(___cxa_finalize, __cxa_finalize);
