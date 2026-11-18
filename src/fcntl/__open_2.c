#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <fcntl.h>
#include "libc.h"

int __open_2(const char *path, int oflag)
{
	if ((oflag & O_CREAT) || (oflag & O_TMPFILE) == O_TMPFILE)
		__chk_fail();
	return open(path, oflag);
}

#undef open64
weak_alias(__open_2, __open64_2);
