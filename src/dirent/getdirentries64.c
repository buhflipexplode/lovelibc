#define _GNU_SOURCE
#include <dirent.h>
#include <unistd.h>
#include <limits.h>
#include <errno.h>
#include "syscall.h"

ssize_t getdirentries64(int fd, char *restrict buf, size_t nbytes, off64_t *restrict basep)
{
	int saved_errno = errno;
	off64_t base = lseek(fd, 0, SEEK_CUR);
	int lseek_err = (base < 0) ? errno : 0;

	if (lseek_err == EBADF)
		return -1;

	if (nbytes > INT_MAX) nbytes = INT_MAX;
	ssize_t r = syscall(SYS_getdents, fd, buf, nbytes);
	if (r < 0)
		return -1;

	if (lseek_err) {
		errno = lseek_err;
		return -1;
	}

	if (basep) *basep = base;
	errno = saved_errno;
	return r;
}
