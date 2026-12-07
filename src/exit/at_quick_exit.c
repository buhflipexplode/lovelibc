#include <stdlib.h>
#include <stdint.h>
#include "libc.h"
#include "lock.h"
#include "fork_impl.h"

#define malloc __libc_malloc
#define calloc __libc_calloc
#define realloc undef
#define free undef

#define COUNT 32

static struct qfl
{
	struct qfl *next;
	void (*f[COUNT])(void *);
	void *a[COUNT];
	void *dso[COUNT];
} builtin, *head;

static int slot;
static volatile int lock[1];
volatile int *const __at_quick_exit_lockptr = lock;

static void call(void *p)
{
	((void (*)(void))(uintptr_t)p)();
}

static inline int addr_in_range(const void *p, size_t start, size_t len)
{
	return (size_t)(uintptr_t)p - start < len;
}

static void cancel_quick_match(void *dso, size_t start, size_t len)
{
	struct qfl *fl;
	int idx;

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
			fl->f[idx] = 0;
			fl->a[idx] = 0;
			fl->dso[idx] = 0;
		}
	}
	UNLOCK(lock);
}

hidden void __unregister_at_quick_exit(void *dso)
{
	if (dso) cancel_quick_match(dso, 0, 0);
}

hidden void __unregister_at_quick_exit_range(size_t start, size_t len)
{
	if (len) cancel_quick_match(0, start, len);
}

void __funcs_on_quick_exit(void)
{
	void (*func)(void *), *arg;
	LOCK(lock);
	for (; head; head = head->next, slot = COUNT) while (slot-- > 0) {
		func = head->f[slot];
		arg = head->a[slot];
		if (!func) continue;
		head->f[slot] = 0;
		UNLOCK(lock);
		func(arg);
		LOCK(lock);
	}
	UNLOCK(lock);
}

static int register_quick(void (*func)(void *), void *arg, void *dso)
{
	if (!func) return -1;
	LOCK(lock);
	if (!head) head = &builtin;
	if (slot == COUNT) {
		struct qfl *new_fl = calloc(sizeof(struct qfl), 1);
		if (!new_fl) {
			UNLOCK(lock);
			return -1;
		}
		new_fl->next = head;
		head = new_fl;
		slot = 0;
	}
	head->f[slot] = func;
	head->a[slot] = arg;
	head->dso[slot] = dso;
	slot++;
	UNLOCK(lock);
	return 0;
}

int __cxa_at_quick_exit(void (*func)(void *), void *dso_handle)
{
	return register_quick(func, 0, dso_handle);
}

int at_quick_exit(void (*func)(void))
{
	if (!func) return -1;
	return register_quick(call, (void *)(uintptr_t)func, 0);
}
