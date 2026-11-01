#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include "atomic.h"

int __strfrom_parse(const char *format, int *prec, int is_ldbl, char *fmt)
{
	const char *p;
	int has_prec = 0;
	int val = 0;
	int i = 0;

	if (!format || *format != '%')
		a_crash();
	p = format + 1;
	if (*p == '.') {
		has_prec = 1;
		p++;
		while (*p >= '0' && *p <= '9') {
			int d = *p - '0';
			if (val > (INT_MAX - d) / 10) {
				errno = EOVERFLOW;
				return -1;
			}
			val = val * 10 + d;
			p++;
		}
	}
	switch (*p) {
	case 'a': case 'A':
	case 'e': case 'E':
	case 'f': case 'F':
	case 'g': case 'G':
		break;
	default:
		a_crash();
	}
	if (p[1] != '\0')
		a_crash();

	fmt[i++] = '%';
	if (has_prec) {
		fmt[i++] = '.';
		fmt[i++] = '*';
	}
	if (is_ldbl)
		fmt[i++] = 'L';
	fmt[i++] = *p;
	fmt[i] = '\0';
	*prec = has_prec ? val : -1;
	return 0;
}
