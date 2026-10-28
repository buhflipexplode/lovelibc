#include "pthread_impl.h"
#include <stdlib.h>

int pthread_attr_destroy(pthread_attr_t *a)
{
	if (a->_a_sigmask) {
		__libc_free((void *)a->_a_sigmask);
		a->_a_sigmask = 0;
	}
	return 0;
}
