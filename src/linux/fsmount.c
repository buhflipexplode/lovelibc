#include <errno.h>
#include <sys/mount.h>
#include "syscall.h"

int fsmount(int fd, unsigned int flags, unsigned int ms_flags)
{
#ifdef SYS_fsmount
	return syscall(SYS_fsmount, fd, flags, ms_flags);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
