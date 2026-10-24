#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <arpa/inet.h>
#include "libc.h"

const char *__inet_ntop_chk(int af, const void *restrict src, char *restrict dst, socklen_t size, size_t dst_size)
{
	if ((size_t)size > dst_size) __chk_fail();
	return inet_ntop(af, src, dst, size);
}
