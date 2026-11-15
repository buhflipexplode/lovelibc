#include <errno.h>
#include <sys/mount.h>
#include "syscall.h"

int fsopen(const char *fs_name, unsigned int flags)
{
#ifdef SYS_fsopen
	return syscall(SYS_fsopen, fs_name, flags);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
