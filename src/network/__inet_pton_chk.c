#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <arpa/inet.h>
#include <sys/socket.h>
#include "libc.h"

int __inet_pton_chk(int af, const char *restrict src, void *restrict dst, size_t dst_size)
{
	if (af == AF_INET && dst_size < 4) __chk_fail();
	if (af == AF_INET6 && dst_size < 16) __chk_fail();
	return inet_pton(af, src, dst);
}
