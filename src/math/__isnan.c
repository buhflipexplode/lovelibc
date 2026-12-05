#include "libm.h"
#include "libc.h"

int __isnan(double x)
{
	union {
		double f;
		uint64_t i;
	} u = { x };
	return (u.i & (-1ULL >> 1)) > (0x7ffULL << 52);
}

weak_alias(__isnan, isnan);
