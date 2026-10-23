#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

wchar_t *__wcscat_chk(wchar_t *restrict dest, const wchar_t *restrict src, size_t destlen)
{
	size_t dlen = wcsnlen(dest, destlen);
	if (dlen == destlen) __chk_fail();
	size_t slen = wcslen(src);
	if (slen >= destlen - dlen) __chk_fail();
	wmemcpy(dest + dlen, src, slen + 1);
	return dest;
}
