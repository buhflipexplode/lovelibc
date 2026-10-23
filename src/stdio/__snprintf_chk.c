#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdio.h>
#include <stdarg.h>

int __vsnprintf_chk(char *restrict, size_t, int, size_t, const char *restrict, va_list);

int __snprintf_chk(char *restrict s, size_t maxlen, int flag, size_t slen, const char *restrict format, ...)
{
	int ret;
	va_list ap;
	va_start(ap, format);
	ret = __vsnprintf_chk(s, maxlen, flag, slen, format, ap);
	va_end(ap);
	return ret;
}
