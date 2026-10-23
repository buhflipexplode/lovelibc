#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdlib.h>
#include "libc.h"

size_t __mbstowcs_chk(wchar_t *restrict dst, const char *restrict src, size_t len, size_t dstlen)
{
	if (dst && dstlen < len) __chk_fail();
	return mbstowcs(dst, src, len);
}
