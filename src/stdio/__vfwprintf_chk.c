#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "stdio_chk.h"

int __vfwprintf_chk(FILE *restrict fp, int flag, const wchar_t *restrict format, va_list ap)
{
	return __vfwprintf_chk_impl(fp, format, ap, flag);
}
