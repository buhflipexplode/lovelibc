#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <sys/socket.h>
#include "libc.h"

ssize_t __recvfrom_chk(int fd, void *restrict buf, size_t n, size_t buflen, int flags, struct sockaddr *restrict addr, socklen_t *restrict addr_len)
{
	if (n > buflen) __chk_fail();
	return recvfrom(fd, buf, n, flags, addr, addr_len);
}
