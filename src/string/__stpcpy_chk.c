#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

char *__stpcpy_chk(char *restrict dest, const char *restrict src, size_t destlen)
{
	size_t len = strlen(src);
	if (len >= destlen) __chk_fail();
	return (char *)memcpy(dest, src, len + 1) + len;
}
