#define _GNU_SOURCE
#include "pthread_impl.h"
#include <string.h>

#define MIN(a,b) ((a)<(b) ? (a) : (b))
#define MAX(a,b) ((a)>(b) ? (a) : (b))

int pthread_setattr_default_np(const pthread_attr_t *attrp)
{
	/* Reject anything in the attr object other than stack/guard/sigmask. */
	pthread_attr_t tmp = *attrp, zero = { 0 };
	tmp._a_stacksize = 0;
	tmp._a_guardsize = 0;
	tmp._a_sigmask = 0;
	if (memcmp(&tmp, &zero, sizeof tmp))
		return EINVAL;

	unsigned stack = MIN(attrp->_a_stacksize, DEFAULT_STACK_MAX);
	unsigned guard = MIN(attrp->_a_guardsize, DEFAULT_GUARD_MAX);
	int has_dm = (attrp->_a_sigmask != 0);
	sigset_t dm;
	if (has_dm) dm = *(const sigset_t *)attrp->_a_sigmask;

	__inhibit_ptc();
	__default_stacksize = MAX(__default_stacksize, stack);
	__default_guardsize = MAX(__default_guardsize, guard);
	if (has_dm) {
		__default_sigmask = dm;
		__default_sigmask_set = 1;
	} else {
		__default_sigmask_set = 0;
		memset(&__default_sigmask, 0, sizeof __default_sigmask);
	}
	__release_ptc();

	return 0;
}

int pthread_getattr_default_np(pthread_attr_t *attrp)
{
	sigset_t dm;
	int has_dm;
	__acquire_ptc();
	*attrp = (pthread_attr_t) {
		._a_stacksize = __default_stacksize,
		._a_guardsize = __default_guardsize,
	};
	has_dm = __default_sigmask_set;
	if (has_dm) dm = __default_sigmask;
	__release_ptc();
	if (has_dm)
		return pthread_attr_setsigmask_np(attrp, &dm);
	return 0;
}
