#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "stdio_chk.h"

int __vprintf_chk(int flag, const char *restrict format, va_list ap)
{
	return __vfprintf_chk_impl(stdout, format, ap, flag);
}
