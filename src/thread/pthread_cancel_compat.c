#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "pthread_impl.h"
#include <setjmp.h>

/* Compatibility support for binaries compiled against setjmp-based
 * pthread_cleanup_push/pop macros (__pthread_register_cancel et al.).
 * On i386, the foreign ABI passes the unwind buffer in %eax (regparm(1)). */
#ifdef __i386__
#define CANCEL_ABI __attribute__((__regparm__(1)))
#else
#define CANCEL_ABI
#endif

CANCEL_ABI void __pthread_register_cancel(__pthread_unwind_buf_t *buf)
{
	struct pthread *self = __pthread_self();
	buf->__pad[0] = self->cancel_unwind_buf;
	self->cancel_unwind_buf = buf;
}

CANCEL_ABI void __pthread_unregister_cancel(__pthread_unwind_buf_t *buf)
{
	struct pthread *self = __pthread_self();
	if (self->cancel_unwind_buf == buf) {
		self->cancel_unwind_buf = buf->__pad[0];
	} else {
		__pthread_unwind_buf_t *cur = self->cancel_unwind_buf;
		while (cur && cur->__pad[0] != buf)
			cur = cur->__pad[0];
		if (cur)
			cur->__pad[0] = buf->__pad[0];
	}
}

void __pthread_unwind_chain(struct pthread *self)
{
	__pthread_unwind_buf_t *ub = self->cancel_unwind_buf;
	if (!ub)
		return;
	self->cancel_unwind_buf = ub->__pad[0];
	_longjmp((void *)ub->__cancel_jmp_buf[0].__cancel_jmp_buf, 1);
}

CANCEL_ABI _Noreturn void __pthread_unwind_next(__pthread_unwind_buf_t *buf)
{
	struct pthread *self = __pthread_self();
	while (self->cancelbuf) {
		void (*f)(void *) = self->cancelbuf->__f;
		void *x = self->cancelbuf->__x;
		self->cancelbuf = self->cancelbuf->__next;
		f(x);
	}
	if (buf && self->cancel_unwind_buf == buf)
		self->cancel_unwind_buf = buf->__pad[0];
	__pthread_unwind_chain(self);
	__pthread_exit(self->result);
}
