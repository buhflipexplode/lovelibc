#define _GNU_SOURCE
#include "pthread_impl.h"
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

int pthread_attr_setsigmask_np(pthread_attr_t *a, const sigset_t *sigmask)
{
	sigset_t *dst;
	int saved_errno;

	if (!sigmask) {
		if (a->_a_sigmask) {
			saved_errno = errno;
			__libc_free((void *)a->_a_sigmask);
			errno = saved_errno;
			a->_a_sigmask = 0;
		}
		return 0;
	}

	dst = (sigset_t *)a->_a_sigmask;
	if (!dst) {
		saved_errno = errno;
		dst = __libc_malloc(sizeof *dst);
		errno = saved_errno;
		if (!dst)
			return ENOMEM;
		a->_a_sigmask = (unsigned long)dst;
	}
	*dst = *sigmask;
	__clear_internal_sigs(dst->__bits);
	return 0;
}

int pthread_attr_getsigmask_np(const pthread_attr_t *a, sigset_t *sigmask)
{
	if (!a->_a_sigmask) {
		sigemptyset(sigmask);
		return PTHREAD_ATTR_NO_SIGMASK_NP;
	}
	*sigmask = *(const sigset_t *)a->_a_sigmask;
	return 0;
}
