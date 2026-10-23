#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdlib.h>
#include <wchar.h>
#include <string.h>
#include <limits.h>
#include "libc.h"

size_t __wcrtomb_chk(char *restrict s, wchar_t wc, mbstate_t *restrict ps, size_t buflen)
{
	if (!s) return wcrtomb(0, L'\0', ps);
	char buf[MB_LEN_MAX];
	size_t res = wcrtomb(buf, wc, ps);
	if (res == (size_t)-1) return (size_t)-1;
	if (res > buflen) __chk_fail();
	memcpy(s, buf, res);
	return res;
}
