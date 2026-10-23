#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdio.h>
#include <stdarg.h>

int __vsprintf_chk(char *restrict, int, size_t, const char *restrict, va_list);

int __sprintf_chk(char *restrict s, int flag, size_t slen, const char *restrict format, ...)
{
	int ret;
	va_list ap;
	va_start(ap, format);
	ret = __vsprintf_chk(s, flag, slen, format, ap);
	va_end(ap);
	return ret;
}
