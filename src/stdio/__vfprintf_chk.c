#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "stdio_chk.h"

int __vfprintf_chk(FILE *restrict fp, int flag, const char *restrict format, va_list ap)
{
	return __vfprintf_chk_impl(fp, format, ap, flag);
}
