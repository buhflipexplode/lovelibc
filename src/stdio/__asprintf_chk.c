#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdio.h>
#include <stdarg.h>

int __vasprintf_chk(char **restrict, int, const char *restrict, va_list);

int __asprintf_chk(char **restrict result_ptr, int flag, const char *restrict format, ...)
{
	int ret;
	va_list ap;
	va_start(ap, format);
	ret = __vasprintf_chk(result_ptr, flag, format, ap);
	va_end(ap);
	return ret;
}
