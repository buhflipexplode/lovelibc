#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <unistd.h>
#include "libc.h"

ssize_t __readlinkat_chk(int fd, const char *restrict path, char *restrict buf, size_t len, size_t buflen)
{
	if (len > buflen) __chk_fail();
	return readlinkat(fd, path, buf, len);
}
