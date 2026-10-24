#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <unistd.h>
#include "libc.h"

ssize_t __pread_chk(int fd, void *buf, size_t nbytes, off_t offset, size_t buflen)
{
	if (nbytes > buflen) __chk_fail();
	return pread(fd, buf, nbytes, offset);
}
