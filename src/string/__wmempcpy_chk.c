#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

wchar_t *__wmempcpy_chk(wchar_t *restrict s1, const wchar_t *restrict s2, size_t n, size_t ns1)
{
	if (ns1 < n) __chk_fail();
	return wmemcpy(s1, s2, n) + n;
}
