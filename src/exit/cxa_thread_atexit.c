#include <errno.h>
#include <stdlib.h>
#include "libc.h"
#include "pthread_impl.h"

#define calloc __libc_calloc
#define free __libc_free

struct tls_dtor {
	void (*dtor)(void *);
	void *obj;
	void *dso;
	struct tls_dtor *next;
};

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
	node->next = self->tls_dtors;
	self->tls_dtors = node;
	return 0;
}

void __cxa_thread_run_dtors(void)
{
	pthread_t self = __pthread_self();
	struct tls_dtor *node;
	while ((node = self->tls_dtors)) {
		void (*dtor)(void *) = node->dtor;
		void *obj = node->obj;
		self->tls_dtors = node->next;
		free(node);
		dtor(obj);
	}
}
