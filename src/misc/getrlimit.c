#include <sys/resource.h>
#include <errno.h>
#include "syscall.h"

#define FIX(x) do{ if ((x)>=SYSCALL_RLIM_INFINITY) (x)=RLIM_INFINITY; }while(0)

int getrlimit(int resource, struct rlimit *rlim)
{
	int ret = syscall(SYS_prlimit64, 0, resource, 0, rlim);
	if (!ret) {
		FIX(rlim->rlim_cur);
		FIX(rlim->rlim_max);
	}
#ifdef SYS_getrlimit
	unsigned long k_rlim[2];
	if (!ret || errno != ENOSYS)
		return ret;
	if (syscall(SYS_getrlimit, resource, k_rlim) < 0)
		return -1;
	rlim->rlim_cur = k_rlim[0] == -1UL ? RLIM_INFINITY : k_rlim[0];
	rlim->rlim_max = k_rlim[1] == -1UL ? RLIM_INFINITY : k_rlim[1];
	FIX(rlim->rlim_cur);
	FIX(rlim->rlim_max);
	return 0;
#else
	return ret;
#endif
}

#undef getrlimit64
weak_alias(getrlimit, getrlimit64);

#ifdef __i386__
int __rlim32_getrlimit(int resource, unsigned int *r32)
{
	struct rlimit r64;
	if (!r32) {
		errno = EFAULT;
		return -1;
	}
	if (getrlimit(resource, &r64) < 0)
		return -1;
	r32[0] = r64.rlim_cur >= 0xffffffffULL ? 0xffffffffU : (unsigned int)r64.rlim_cur;
	r32[1] = r64.rlim_max >= 0xffffffffULL ? 0xffffffffU : (unsigned int)r64.rlim_max;
	return 0;
}
#endif
