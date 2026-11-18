#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <fcntl.h>
#include "libc.h"

int __openat_2(int fd, const char *path, int oflag)
{
	if ((oflag & O_CREAT) || (oflag & O_TMPFILE) == O_TMPFILE)
		__chk_fail();
	return openat(fd, path, oflag);
}

#undef openat64
weak_alias(__openat_2, __openat64_2);
