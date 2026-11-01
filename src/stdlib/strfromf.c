#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int strfromf(char *restrict dest, size_t size, const char *restrict format, float fp)
{
	char fmt[8];
	int prec;
	double d;

	if (__strfrom_parse(format, &prec, 0, fmt) < 0)
		return -1;
	d = (double)fp;
	if (isnan(fp) && !!signbit(d) != !!signbit(fp))
		d = -d;
	if (prec >= 0)
		return snprintf(dest, size, fmt, prec, d);
	return snprintf(dest, size, fmt, d);
}
