#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdlib.h>
#include "libc.h"

size_t __wcstombs_chk(char *restrict dst, const wchar_t *restrict src, size_t len, size_t dstlen)
{
	if (dst && dstlen < len) __chk_fail();
	return wcstombs(dst, src, len);
}
