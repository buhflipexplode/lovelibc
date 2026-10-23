#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "stdio_chk.h"

int __printf_chk(int flag, const char *restrict format, ...)
{
	int ret;
	va_list ap;
	va_start(ap, format);
	ret = __vfprintf_chk_impl(stdout, format, ap, flag);
	va_end(ap);
	return ret;
}
