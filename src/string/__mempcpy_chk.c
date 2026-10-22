#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

void *__mempcpy_chk(void *restrict dest, const void *restrict src, size_t len, size_t destlen)
{
	if (destlen < len) __chk_fail();
	return mempcpy(dest, src, len);
}
