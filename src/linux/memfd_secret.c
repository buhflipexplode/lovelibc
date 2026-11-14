#define _GNU_SOURCE
#include <errno.h>
#include <sys/mman.h>
#include "syscall.h"

int memfd_secret(unsigned int flags)
{
#ifdef SYS_memfd_secret
	return syscall(SYS_memfd_secret, flags);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
