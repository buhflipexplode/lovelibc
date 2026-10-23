#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdarg.h>

int __vdprintf_chk(int, int, const char *restrict, va_list);

int __dprintf_chk(int fd, int flag, const char *restrict format, ...)
{
	int ret;
	va_list ap;
	va_start(ap, format);
	ret = __vdprintf_chk(fd, flag, format, ap);
	va_end(ap);
	return ret;
}
