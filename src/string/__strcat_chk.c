#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

char *__strcat_chk(char *restrict dest, const char *restrict src, size_t destlen)
{
	size_t dlen = strnlen(dest, destlen);
	if (dlen == destlen) __chk_fail();
	size_t slen = strlen(src);
	if (slen >= destlen - dlen) __chk_fail();
	memcpy(dest + dlen, src, slen + 1);
	return dest;
}
