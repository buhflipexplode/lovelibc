#include "libm.h"

int __finite(double x)
{
	union {
		double f;
		uint64_t i;
	} u = { x };
	return (u.i & (-1ULL >> 1)) < (0x7ffULL << 52);
}
