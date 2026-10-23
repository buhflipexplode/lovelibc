#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "stdio_chk.h"
#include "libc.h"

int __vsnprintf_chk(char *restrict s, size_t maxlen, int flag, size_t slen, const char *restrict format, va_list ap)
{
	if (slen < maxlen) __chk_fail();
	return __vsnprintf_chk_impl(s, maxlen, format, ap, flag);
}
