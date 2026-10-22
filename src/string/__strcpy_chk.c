#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

char *__strcpy_chk(char *restrict dest, const char *restrict src, size_t destlen)
{
	size_t len = strlen(src);
	if (len >= destlen) __chk_fail();
	return memcpy(dest, src, len + 1);
}
