#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

char *__strncat_chk(char *restrict dest, const char *restrict src, size_t n, size_t destlen)
{
	size_t dlen = strnlen(dest, destlen);
	if (dlen == destlen) __chk_fail();
	size_t slen = strnlen(src, n);
	if (slen >= destlen - dlen) __chk_fail();
	memcpy(dest + dlen, src, slen);
	dest[dlen + slen] = 0;
	return dest;
}
