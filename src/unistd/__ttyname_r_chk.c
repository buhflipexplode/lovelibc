#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <unistd.h>
#include "libc.h"

int __ttyname_r_chk(int fd, char *buf, size_t buflen, size_t nreal)
{
	if (buflen > nreal) __chk_fail();
	return ttyname_r(fd, buf, buflen);
}
