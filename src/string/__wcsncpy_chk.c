#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

wchar_t *__wcsncpy_chk(wchar_t *restrict dest, const wchar_t *restrict src, size_t n, size_t destlen)
{
	if (destlen < n) __chk_fail();
	return wcsncpy(dest, src, n);
}
