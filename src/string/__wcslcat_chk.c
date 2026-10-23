#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

size_t __wcslcat_chk(wchar_t *restrict dest, const wchar_t *restrict src, size_t n, size_t destlen)
{
	if (destlen < n) __chk_fail();
	size_t dlen = wcsnlen(dest, n);
	size_t slen = wcslen(src);
	if (dlen < n) {
		size_t rem = n - dlen - 1;
		size_t copy = slen < rem ? slen : rem;
		wmemcpy(dest + dlen, src, copy);
		dest[dlen + copy] = 0;
	}
	return dlen + slen;
}
