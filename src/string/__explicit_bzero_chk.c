#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include "libc.h"

void __explicit_bzero_chk(void *dest, size_t len, size_t destlen)
{
	if (destlen < len) __chk_fail();
	explicit_bzero(dest, len);
}
