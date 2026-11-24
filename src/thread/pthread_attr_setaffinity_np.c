#define _GNU_SOURCE
#include "pthread_impl.h"
#include <errno.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CPUSET_SIZE (1UL << 20)

int pthread_attr_setaffinity_np(pthread_attr_t *a, size_t cpusetsize, const cpu_set_t *cpuset)
{
	struct __attr_cpuset *dst;
	int saved_errno;

	if (!cpuset) {
		if (a->_a_cpuset) {
			saved_errno = errno;
			__libc_free((void *)a->_a_cpuset);
			errno = saved_errno;
			a->_a_cpuset = 0;
		}
		return 0;
	}

	if (!cpusetsize || cpusetsize > MAX_CPUSET_SIZE)
		return EINVAL;

	const unsigned char *bytes = (const unsigned char *)cpuset;
	int any = 0;
	for (size_t i = 0; i < cpusetsize; i++) {
		if (bytes[i]) {
			any = 1;
			break;
		}
	}
	if (!any)
		return EINVAL;

	saved_errno = errno;
	dst = __libc_malloc(sizeof *dst + cpusetsize);
	errno = saved_errno;
	if (!dst)
		return ENOMEM;

	dst->size = cpusetsize;
	memcpy(dst->data, bytes, cpusetsize);

	if (a->_a_cpuset) {
		saved_errno = errno;
		__libc_free((void *)a->_a_cpuset);
		errno = saved_errno;
	}
	a->_a_cpuset = (unsigned long)dst;
	return 0;
}

int pthread_attr_getaffinity_np(const pthread_attr_t *a, size_t cpusetsize, cpu_set_t *cpuset)
{
	if (!cpuset || !cpusetsize)
		return EINVAL;

	if (!a->_a_cpuset) {
		memset(cpuset, 0xff, cpusetsize);
		return 0;
	}

	const struct __attr_cpuset *src = (const void *)a->_a_cpuset;
	for (size_t i = cpusetsize; i < src->size; i++) {
		if (src->data[i])
			return EINVAL;
	}

	size_t n = src->size < cpusetsize ? src->size : cpusetsize;
	memcpy(cpuset, src->data, n);
	if (cpusetsize > n)
		memset((unsigned char *)cpuset + n, 0, cpusetsize - n);
	return 0;
}
