#define _GNU_SOURCE
#include <sys/mman.h>
#include <errno.h>
#include "syscall.h"

int mseal(void *addr, size_t len, unsigned long flags)
{
#ifdef SYS_mseal
	return syscall(SYS_mseal, addr, len, flags);
#else
	errno = ENOSYS;
	return -1;
#endif
}
