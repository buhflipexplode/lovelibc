#include <errno.h>
#include "syscall.h"

long get_mempolicy(int *mode, unsigned long *nodemask,
                   unsigned long maxnode, void *addr,
                   unsigned long flags)
{
#ifdef SYS_get_mempolicy
	return syscall(SYS_get_mempolicy, mode, nodemask, maxnode, addr, flags);
#else
	(void)mode;
	(void)nodemask;
	(void)maxnode;
	(void)addr;
	(void)flags;
	return __syscall_ret(-ENOSYS);
#endif
}
