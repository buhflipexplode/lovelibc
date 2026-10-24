#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <sys/socket.h>
#include "libc.h"

ssize_t __recv_chk(int fd, void *buf, size_t n, size_t buflen, int flags)
{
	if (n > buflen) __chk_fail();
	return recv(fd, buf, n, flags);
}
