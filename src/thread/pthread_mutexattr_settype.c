#include "pthread_impl.h"

int pthread_mutexattr_settype(pthread_mutexattr_t *a, int type)
{
	if ((unsigned)type > 3) return EINVAL;
	if (type == 3) type = PTHREAD_MUTEX_NORMAL;
	a->__attr = (a->__attr & ~3) | type;
	return 0;
}
