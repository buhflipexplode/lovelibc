#include "libm.h"
#include "libc.h"

int __isinff(float x)
{
	union {
		float f;
		uint32_t i;
	} u = { x };
	if ((u.i & 0x7fffffffU) != 0x7f800000U)
		return 0;
	return (u.i >> 31) ? -1 : 1;
}

weak_alias(__isinff, isinff);
