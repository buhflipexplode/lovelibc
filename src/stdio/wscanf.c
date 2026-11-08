#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>

int wscanf(const wchar_t *restrict fmt, ...)
{
	int ret;
	va_list ap;
	va_start(ap, fmt);
	ret = vwscanf(fmt, ap);
	va_end(ap);
	return ret;
}

weak_alias(wscanf,__isoc99_wscanf);

int __isoc23_vwscanf(const wchar_t *restrict, va_list);

int __isoc23_wscanf(const wchar_t *restrict fmt, ...)
{
	int ret;
	va_list ap;
	va_start(ap, fmt);
	ret = __isoc23_vwscanf(fmt, ap);
	va_end(ap);
	return ret;
}
