#define _GNU_SOURCE
#include <unistd.h>
#include "syscall.h"

int close_range(unsigned int fd, unsigned int max_fd, int flags)
{
	return syscall(SYS_close_range, fd, max_fd, flags);
}
