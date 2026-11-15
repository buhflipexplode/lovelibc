#include <errno.h>
#include <sys/mount.h>
#include "syscall.h"

int move_mount(int from_dfd, const char *from_pathname,
	int to_dfd, const char *to_pathname, unsigned int flags)
{
#ifdef SYS_move_mount
	return syscall(SYS_move_mount, from_dfd, from_pathname, to_dfd, to_pathname, flags);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
