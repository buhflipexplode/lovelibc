#include <errno.h>
#include <sys/mount.h>
#include "syscall.h"

int open_tree(int dfd, const char *filename, unsigned int flags)
{
#ifdef SYS_open_tree
	return syscall(SYS_open_tree, dfd, filename, flags);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
