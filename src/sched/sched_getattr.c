#define _GNU_SOURCE
#include <errno.h>
#include <sched.h>
#include "syscall.h"

int sched_getattr(pid_t tid, struct sched_attr *attr, unsigned int size, unsigned int flags)
{
	if (!attr)
		return __syscall_ret(-EINVAL);
	return syscall(SYS_sched_getattr, tid, attr, size, flags);
}
