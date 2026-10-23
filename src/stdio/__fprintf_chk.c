#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "stdio_chk.h"

int __fprintf_chk(FILE *restrict fp, int flag, const char *restrict format, ...)
{
	int ret;
	va_list ap;
	va_start(ap, format);
	ret = __vfprintf_chk_impl(fp, format, ap, flag);
	va_end(ap);
	return ret;
}
