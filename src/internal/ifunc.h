#ifndef _INTERNAL_IFUNC_H
#define _INTERNAL_IFUNC_H

#include <stdint.h>
#include "libc.h"

#if defined(__aarch64__) || defined(__loongarch__)
#include <sys/ifunc.h>
#endif

static inline void *__call_ifunc_resolver(uintptr_t addr)
{
#if defined(__aarch64__)
	__ifunc_arg_t arg = {
		._size = sizeof arg,
		._hwcap = __hwcap,
		._hwcap2 = __hwcap2,
		._hwcap3 = __hwcap3,
		._hwcap4 = __hwcap4,
	};
	return ((void *(*)(uint64_t, const __ifunc_arg_t *))addr)(
		(uint64_t)__hwcap | _IFUNC_ARG_HWCAP, &arg);
#elif defined(__loongarch__)
	__ifunc_arg_t arg = {
		._size = sizeof arg,
		._hwcap = __hwcap,
	};
	return ((void *(*)(const __ifunc_arg_t *))addr)(&arg);
#elif defined(__arm__) || defined(__powerpc__) || defined(__powerpc64__) \
	|| defined(__s390__) || defined(__s390x__)
	return ((void *(*)(unsigned long))addr)((unsigned long)__hwcap);
#elif defined(__riscv)
	return ((void *(*)(uint64_t, void *, void *))addr)((uint64_t)__hwcap, 0, 0);
#elif defined(__sparc__)
	return ((void *(*)(int))addr)((int)__hwcap);
#else
	return ((void *(*)(void))addr)();
#endif
}

#endif
