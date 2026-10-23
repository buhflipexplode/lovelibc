#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

size_t __wcslcpy_chk(wchar_t *restrict dest, const wchar_t *restrict src, size_t n, size_t destlen)
{
	if (destlen < n) __chk_fail();
	size_t slen = wcslen(src);
	if (n > 0) {
		size_t copy = slen < n - 1 ? slen : n - 1;
		wmemcpy(dest, src, copy);
		dest[copy] = 0;
	}
	return slen;
}
