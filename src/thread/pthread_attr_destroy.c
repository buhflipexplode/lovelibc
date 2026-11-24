#include "pthread_impl.h"
#include <stdlib.h>

int pthread_attr_destroy(pthread_attr_t *a)
{
	if (a->_a_sigmask) {
		__libc_free((void *)a->_a_sigmask);
		a->_a_sigmask = 0;
	}
	if (a->_a_cpuset) {
		__libc_free((void *)a->_a_cpuset);
		a->_a_cpuset = 0;
	}
	return 0;
}
