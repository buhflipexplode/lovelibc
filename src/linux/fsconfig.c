#include <errno.h>
#include <sys/mount.h>
#include "syscall.h"

int fsconfig(int fd, unsigned int cmd, const char *key, const void *value, int aux)
{
#ifdef SYS_fsconfig
	return syscall(SYS_fsconfig, fd, cmd, key, value, aux);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
