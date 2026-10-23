#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "stdio_chk.h"

int __vwprintf_chk(int flag, const wchar_t *restrict format, va_list ap)
{
	return __vfwprintf_chk_impl(stdout, format, ap, flag);
}
