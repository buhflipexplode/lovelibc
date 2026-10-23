#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

wchar_t *__wcpcpy_chk(wchar_t *restrict dest, const wchar_t *restrict src, size_t destlen)
{
	size_t len = wcslen(src);
	if (len >= destlen) __chk_fail();
	return wmemcpy(dest, src, len + 1) + len;
}
