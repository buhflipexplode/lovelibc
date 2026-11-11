#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include "libc.h"
#include "lock.h"
#include "pthread_impl.h"

#define calloc __libc_calloc
#define free __libc_free

struct tls_dtor {
	void (*dtor)(void *);
	void *obj;
	void *dso;
	struct tls_dtor *next;
};

static volatile int tls_dtor_lock[1];

int __cxa_thread_atexit_impl(void (*dtor)(void *), void *obj, void *dso_symbol)
{
	int saved_errno = errno;
	struct tls_dtor *node = calloc(1, sizeof *node);
	if (!node) abort();
	errno = saved_errno;

	node->dtor = dtor;
	node->obj = obj;
	node->dso = dso_symbol;

	pthread_t self = __pthread_self();
	LOCK(tls_dtor_lock);
	node->next = self->tls_dtors;
	self->tls_dtors = node;
	UNLOCK(tls_dtor_lock);
	return 0;
}

void __cxa_thread_run_dtors(void)
{
	pthread_t self = __pthread_self();
	struct tls_dtor *node;
	for (;;) {
		LOCK(tls_dtor_lock);
		node = self->tls_dtors;
		if (node) self->tls_dtors = node->next;
		UNLOCK(tls_dtor_lock);
		if (!node) break;
		void (*dtor)(void *) = node->dtor;
		void *obj = node->obj;
		free(node);
		dtor(obj);
	}
}

int __has_tls_dtors_in_range(size_t start, size_t len)
{
	if (!len) return 0;
	sigset_t set;
	pthread_t self = __pthread_self(), td;
	int found = 0;

	__block_app_sigs(&set);
	__tl_lock();
	LOCK(tls_dtor_lock);
	td = self;
	do {
		for (struct tls_dtor *n = td->tls_dtors; n; n = n->next) {
			if ((size_t)(uintptr_t)n->dtor - start < len
			    || (size_t)(uintptr_t)n->dso - start < len) {
				found = 1;
				break;
			}
		}
		td = td->next;
	} while (!found && td && td != self);
	UNLOCK(tls_dtor_lock);
	__tl_unlock();
	__restore_sigs(&set);
	return found;
}
