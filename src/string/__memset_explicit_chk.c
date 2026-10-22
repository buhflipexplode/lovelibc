#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

void *__memset_explicit_chk(void *dest, int c, size_t len, size_t destlen)
{
	if (destlen < len) __chk_fail();
	dest = memset(dest, c, len);
	__asm__ __volatile__ ("" : : "r"(dest) : "memory");
	return dest;
}
