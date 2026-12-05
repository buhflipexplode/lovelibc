#include "libm.h"
#include "libc.h"

#if LDBL_MANT_DIG == 53 && LDBL_MAX_EXP == 1024
int __isinfl(long double x)
{
	return __isinf(x);
}
#elif LDBL_MANT_DIG == 64 && LDBL_MAX_EXP == 16384
int __isinfl(long double x)
{
	union ldshape u = { x };
	if ((u.i.se & 0x7fff) != 0x7fff)
		return 0;
	if (__BYTE_ORDER == __LITTLE_ENDIAN) {
		if (u.i.m != 0x8000000000000000ULL)
			return 0;
	} else {
		if ((u.i.m << 1) != 0)
			return 0;
	}
	return (u.i.se >> 15) ? -1 : 1;
}
#elif LDBL_MANT_DIG == 113 && LDBL_MAX_EXP == 16384
int __isinfl(long double x)
{
	union ldshape u = { x };
	int sign = u.i.se >> 15;
	if ((u.i.se & 0x7fff) != 0x7fff)
		return 0;
	u.i.se = 0;
	if (u.i2.lo | u.i2.hi)
		return 0;
	return sign ? -1 : 1;
}
#endif

weak_alias(__isinfl, isinfl);
