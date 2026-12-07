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

enum {
	EXIT_FUNC_CXA = 0,
	EXIT_FUNC_ON_EXIT = 1,
};

static struct fl
{
	struct fl *next;
	void (*f[COUNT])(void *);
	void *a[COUNT];
	void *dso[COUNT];
	unsigned char kind[COUNT];
} builtin, *head;

static int finished_atexit;
static int slot;
static volatile int lock[1];
volatile int *const __atexit_lockptr = lock;

static void invoke_exit_func(void (*func)(void *), void *arg, unsigned char kind, int code)
{
	if (kind == EXIT_FUNC_ON_EXIT)
		((void (*)(int, void *))(uintptr_t)func)(code, arg);
	else
		func(arg);
}

void __funcs_on_exit(int code)
{
	void (*func)(void *), *arg;
	unsigned char kind;
	LOCK(lock);
	for (; head; head=head->next, slot=COUNT) while(slot-->0) {
		func = head->f[slot];
		arg = head->a[slot];
		kind = head->kind[slot];
		if (!func) continue;
		head->f[slot] = 0;
		head->kind[slot] = 0;
		UNLOCK(lock);
		invoke_exit_func(func, arg, kind, code);
		LOCK(lock);
	}
	/* Unlock to prevent deadlock if a global dtor
	 * attempts to call atexit. */
	finished_atexit = 1;
	UNLOCK(lock);
}

static void dummy_unregister(void *dso)
{
}

static void dummy_unregister_range(size_t start, size_t len)
{
}

weak_alias(dummy_unregister, __unregister_atfork);
weak_alias(dummy_unregister_range, __unregister_atfork_range);

void __unregister_at_quick_exit(void *);
void __unregister_at_quick_exit_range(size_t, size_t);
weak_alias(dummy_unregister, __unregister_at_quick_exit);
weak_alias(dummy_unregister_range, __unregister_at_quick_exit_range);

static void call(void *p);

static inline int addr_in_range(const void *p, size_t start, size_t len)
{
	return (size_t)(uintptr_t)p - start < len;
}

/* Finalize callbacks matching either an exact __dso_handle (__cxa_finalize)
 * or an unmapped DSO segment range (__cxa_finalize_range during dlclose, which
 * also catches plain atexit/on_exit functions registered without a dso tag). */
static void cxa_finalize_match(void *dso, size_t start, size_t len)
{
	struct fl *fl;
	int idx;
restart:
	LOCK(lock);
	for (fl = head, idx = slot; fl; fl = fl->next, idx = COUNT) {
		while (idx-- > 0) {
			void (*func)(void *) = fl->f[idx];
			if (!func) continue;
			int match = dso
				? (fl->dso[idx] == dso)
				: (addr_in_range(fl->dso[idx], start, len)
				   || addr_in_range((const void *)(uintptr_t)func, start, len)
				   || (func == call && addr_in_range(fl->a[idx], start, len)));
			if (!match) continue;
			void *arg = fl->a[idx];
			unsigned char kind = fl->kind[idx];
			fl->f[idx] = 0;
			fl->a[idx] = 0;
			fl->dso[idx] = 0;
			fl->kind[idx] = 0;
			UNLOCK(lock);
			invoke_exit_func(func, arg, kind, 0);
			goto restart;
		}
	}
	UNLOCK(lock);
}

void __cxa_finalize(void *dso)
{
	if (dso) {
		cxa_finalize_match(dso, 0, 0);
		__unregister_at_quick_exit(dso);
		__unregister_atfork(dso);
	}
}

void __cxa_finalize_range(size_t start, size_t len)
{
	if (len) {
		cxa_finalize_match(0, start, len);
		__unregister_at_quick_exit_range(start, len);
		__unregister_atfork_range(start, len);
	}
}

static int register_exit_func(void (*func)(void *), void *arg, void *dso, unsigned char kind)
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
	head->kind[slot] = kind;
	slot++;

	UNLOCK(lock);
	return 0;
}

int __cxa_atexit(void (*func)(void *), void *arg, void *dso)
{
	return register_exit_func(func, arg, dso, EXIT_FUNC_CXA);
}

static void call(void *p)
{
	((void (*)(void))(uintptr_t)p)();
}

int atexit(void (*func)(void))
{
	return register_exit_func(call, (void *)(uintptr_t)func, 0, EXIT_FUNC_CXA);
}

int on_exit(void (*func)(int, void *), void *arg)
{
	if (!func) return -1;
	return register_exit_func((void (*)(void *))(uintptr_t)func, arg, 0, EXIT_FUNC_ON_EXIT);
}
