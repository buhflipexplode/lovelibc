#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdlib.h>
#include "libc.h"

int __wctomb_chk(char *s, wchar_t wc, size_t buflen)
{
	if (!s) return wctomb(0, wc);
	if (buflen < MB_CUR_MAX) __chk_fail();
	return wctomb(s, wc);
}
