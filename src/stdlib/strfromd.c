#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>

int strfromd(char *restrict dest, size_t size, const char *restrict format, double fp)
{
	char fmt[8];
	int prec;

	if (__strfrom_parse(format, &prec, 0, fmt) < 0)
		return -1;
	if (prec >= 0)
		return snprintf(dest, size, fmt, prec, fp);
	return snprintf(dest, size, fmt, fp);
}
