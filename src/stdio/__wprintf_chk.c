#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "stdio_chk.h"

int __wprintf_chk(int flag, const wchar_t *restrict format, ...)
{
	int ret;
	va_list ap;
	va_start(ap, format);
	ret = __vfwprintf_chk_impl(stdout, format, ap, flag);
	va_end(ap);
	return ret;
}
