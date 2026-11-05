#include "libm.h"

int __finitef(float x)
{
	union {
		float f;
		uint32_t i;
	} u = { x };
	return (u.i & 0x7fffffffU) < 0x7f800000U;
}
