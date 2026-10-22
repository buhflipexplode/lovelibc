#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

void *__memset_chk(void *dest, int c, size_t len, size_t destlen)
{
	if (destlen < len) __chk_fail();
	return memset(dest, c, len);
}
