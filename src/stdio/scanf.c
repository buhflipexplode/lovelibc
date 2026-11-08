#include <stdio.h>
#include <stdarg.h>

int scanf(const char *restrict fmt, ...)
{
	int ret;
	va_list ap;
	va_start(ap, fmt);
	ret = vscanf(fmt, ap);
	va_end(ap);
	return ret;
}

weak_alias(scanf,__isoc99_scanf);

int __isoc23_vscanf(const char *restrict, va_list);

int __isoc23_scanf(const char *restrict fmt, ...)
{
	int ret;
	va_list ap;
	va_start(ap, fmt);
	ret = __isoc23_vscanf(fmt, ap);
	va_end(ap);
	return ret;
}
