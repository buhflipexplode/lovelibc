#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdio.h>
#include "libc.h"

size_t __fread_chk(void *restrict ptr, size_t ptrlen, size_t size, size_t n, FILE *restrict stream)
{
	if (size != 0 && n > ptrlen / size) __chk_fail();
	return fread(ptr, size, n, stream);
}

size_t __fread_unlocked_chk(void *restrict ptr, size_t ptrlen, size_t size, size_t n, FILE *restrict stream)
{
	if (size != 0 && n > ptrlen / size) __chk_fail();
	return fread_unlocked(ptr, size, n, stream);
}
