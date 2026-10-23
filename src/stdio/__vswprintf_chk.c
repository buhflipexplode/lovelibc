#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "stdio_chk.h"
#include "libc.h"

int __vswprintf_chk(wchar_t *restrict s, size_t maxlen, int flag, size_t slen, const wchar_t *restrict format, va_list ap)
{
	if (slen < maxlen) __chk_fail();
	return __vswprintf_chk_impl(s, maxlen, format, ap, flag);
}
