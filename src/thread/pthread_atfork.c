#include <pthread.h>
#include <errno.h>
#include "libc.h"
#include "lock.h"
#include "pthread_impl.h"
#include "fork_impl.h"

#define malloc __libc_malloc
#define calloc undef
#define realloc undef
#define free __libc_free

static struct atfork_funcs {
	void (*prepare)(void);
	void (*parent)(void);
	void (*child)(void);
	void *dso;
	struct atfork_funcs *prev, *next;
	size_t refcnt;
	int removed;
} *head, *tail;

static volatile int lock[1];
volatile int *const __atfork_lockptr = lock;

static void unlink_and_free(struct atfork_funcs *p)
{
	if (p->prev) p->prev->next = p->next;
	else head = p->next;
	if (p->next) p->next->prev = p->prev;
	else tail = p->prev;
	free(p);
}

void __fork_handler(int who, void *snap[2])
{
	sigset_t set;
	struct atfork_funcs *s_head, *s_tail, *p;

	if (who < 0) {
		__block_app_sigs(&set);
		LOCK(lock);
		s_head = head;
		s_tail = tail;
		if (s_head) {
			for (p = s_head;;) {
				p->refcnt++;
				if (p == s_tail) break;
				p = p->next;
			}
		}
		UNLOCK(lock);
		__restore_sigs(&set);

		snap[0] = s_head;
		snap[1] = s_tail;
		if (!s_head) return;

		for (p = s_head;;) {
			if (!__atomic_load_n(&p->removed, __ATOMIC_ACQUIRE) && p->prepare)
				p->prepare();
			if (p == s_tail) break;
			p = p->next;
		}
	} else {
		s_head = snap[0];
		s_tail = snap[1];
		if (!s_head) return;

		for (p = s_tail;;) {
			if (!__atomic_load_n(&p->removed, __ATOMIC_ACQUIRE)) {
				if (!who && p->parent) p->parent();
				else if (who && p->child) p->child();
			}
			if (p == s_head) break;
			p = p->prev;
		}

		__block_app_sigs(&set);
		LOCK(lock);
		for (p = s_tail;;) {
			struct atfork_funcs *prev = p->prev;
			int done = (p == s_head);
			if (!--p->refcnt) unlink_and_free(p);
			if (done) break;
			p = prev;
		}
		UNLOCK(lock);
		__restore_sigs(&set);
	}
}

void __unregister_atfork(void *dso)
{
	sigset_t set;
	struct atfork_funcs *p, *next;

	if (!dso) return;

	__block_app_sigs(&set);
	LOCK(lock);
	for (p = head; p; p = next) {
		next = p->next;
		if (p->dso == dso && !__atomic_load_n(&p->removed, __ATOMIC_RELAXED)) {
			__atomic_store_n(&p->removed, 1, __ATOMIC_RELEASE);
			if (!--p->refcnt) unlink_and_free(p);
		}
	}
	UNLOCK(lock);
	__restore_sigs(&set);
}

static inline int addr_in_range(const void *p, size_t start, size_t len)
{
	return (size_t)(uintptr_t)p - start < len;
}

void __unregister_atfork_range(size_t start, size_t len)
{
	sigset_t set;
	struct atfork_funcs *p, *next;

	if (!len) return;

	__block_app_sigs(&set);
	LOCK(lock);
	for (p = head; p; p = next) {
		next = p->next;
		if ((addr_in_range(p->dso, start, len)
		     || addr_in_range((const void *)(uintptr_t)p->prepare, start, len)
		     || addr_in_range((const void *)(uintptr_t)p->parent, start, len)
		     || addr_in_range((const void *)(uintptr_t)p->child, start, len))
		    && !__atomic_load_n(&p->removed, __ATOMIC_RELAXED)) {
			__atomic_store_n(&p->removed, 1, __ATOMIC_RELEASE);
			if (!--p->refcnt) unlink_and_free(p);
		}
	}
	UNLOCK(lock);
	__restore_sigs(&set);
}

int __register_atfork(void (*prepare)(void), void (*parent)(void), void (*child)(void), void *dso_handle)
{
	sigset_t set;
	int saved_errno = errno;
	struct atfork_funcs *new = malloc(sizeof *new);
	errno = saved_errno;
	if (!new) return ENOMEM;

	new->prepare = prepare;
	new->parent = parent;
	new->child = child;
	new->dso = dso_handle;
	new->refcnt = 1;
	new->removed = 0;

	__block_app_sigs(&set);
	LOCK(lock);
	new->next = head;
	new->prev = 0;
	if (head) head->prev = new;
	else tail = new;
	head = new;
	UNLOCK(lock);
	__restore_sigs(&set);
	return 0;
}

int pthread_atfork(void (*prepare)(void), void (*parent)(void), void (*child)(void))
{
	return __register_atfork(prepare, parent, child, 0);
}
