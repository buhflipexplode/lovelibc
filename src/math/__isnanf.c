#include "libm.h"
#include "libc.h"

int __isnanf(float x)
{
	union {
		float f;
		uint32_t i;
	} u = { x };
	return (u.i & 0x7fffffffU) > 0x7f800000U;
}

weak_alias(__isnanf, isnanf);
