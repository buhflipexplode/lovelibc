#include <errno.h>
#include <sys/mount.h>
#include "syscall.h"

int mount_setattr(int dfd, const char *path, unsigned int flags,
	struct mount_attr *uattr, size_t usize)
{
#ifdef SYS_mount_setattr
	return syscall(SYS_mount_setattr, dfd, path, flags, uattr, usize);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
