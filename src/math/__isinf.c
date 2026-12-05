#include "libm.h"
#include "libc.h"

int __isinf(double x)
{
	union {
		double f;
		uint64_t i;
	} u = { x };
	if ((u.i & (-1ULL >> 1)) != (0x7ffULL << 52))
		return 0;
	return (u.i >> 63) ? -1 : 1;
}

weak_alias(__isinf, isinf);
