#include <errno.h>
#include <sys/mount.h>
#include "syscall.h"

int fspick(int dfd, const char *path, unsigned int flags)
{
#ifdef SYS_fspick
	return syscall(SYS_fspick, dfd, path, flags);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
