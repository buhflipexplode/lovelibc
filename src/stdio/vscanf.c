#include <stdio.h>
#include <stdarg.h>

int vscanf(const char *restrict fmt, va_list ap)
{
	return vfscanf(stdin, fmt, ap);
}

weak_alias(vscanf,__isoc99_vscanf);

int __isoc23_vfscanf(FILE *restrict, const char *restrict, va_list);

int __isoc23_vscanf(const char *restrict fmt, va_list ap)
{
	return __isoc23_vfscanf(stdin, fmt, ap);
}
