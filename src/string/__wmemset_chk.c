#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

wchar_t *__wmemset_chk(wchar_t *s, wchar_t c, size_t n, size_t destlen)
{
	if (destlen < n) __chk_fail();
	return wmemset(s, c, n);
}
