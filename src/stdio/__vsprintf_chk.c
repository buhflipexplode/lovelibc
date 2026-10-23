#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <limits.h>
#include "stdio_chk.h"
#include "libc.h"

int __vsprintf_chk(char *restrict s, int flag, size_t slen, const char *restrict format, va_list ap)
{
	int ret;
	if (slen == 0) __chk_fail();
	if (slen == (size_t)-1)
		return __vsnprintf_chk_impl(s, INT_MAX + 1U, format, ap, flag);
	ret = __vsnprintf_chk_impl(s, slen, format, ap, flag);
	if (ret >= 0 && (size_t)ret >= slen) __chk_fail();
	return ret;
}
