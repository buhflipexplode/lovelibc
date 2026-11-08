#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>

int vwscanf(const wchar_t *restrict fmt, va_list ap)
{
	return vfwscanf(stdin, fmt, ap);
}

weak_alias(vwscanf,__isoc99_vwscanf);

int __isoc23_vfwscanf(FILE *restrict, const wchar_t *restrict, va_list);

int __isoc23_vwscanf(const wchar_t *restrict fmt, va_list ap)
{
	return __isoc23_vfwscanf(stdin, fmt, ap);
}
