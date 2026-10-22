#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

char *__strncpy_chk(char *restrict dest, const char *restrict src, size_t n, size_t destlen)
{
	if (destlen < n) __chk_fail();
	return strncpy(dest, src, n);
}
