#define _GNU_SOURCE
#include "pthread_impl.h"

int pthread_rwlockattr_setkind_np(pthread_rwlockattr_t *a, int pref)
{
	if ((unsigned)pref > PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP)
		return EINVAL;
	a->__attr[1] = (unsigned)pref;
	return 0;
}

int pthread_rwlockattr_getkind_np(const pthread_rwlockattr_t *restrict a, int *restrict pref)
{
	*pref = (int)a->__attr[1];
	return 0;
}
