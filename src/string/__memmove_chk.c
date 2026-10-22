#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

void *__memmove_chk(void *dest, const void *src, size_t len, size_t destlen)
{
	if (destlen < len) __chk_fail();
	return memmove(dest, src, len);
}
