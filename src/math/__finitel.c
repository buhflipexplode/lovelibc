#include "libm.h"

#if LDBL_MANT_DIG == 53 && LDBL_MAX_EXP == 1024
int __finitel(long double x)
{
	return __finite(x);
}
#elif LDBL_MANT_DIG == 64 && LDBL_MAX_EXP == 16384
int __finitel(long double x)
{
	union ldshape u = { x };
	int e = u.i.se & 0x7fff;
	return e < 0x7fff && (e == 0 || (int)(u.i.m >> 63));
}
#elif LDBL_MANT_DIG == 113 && LDBL_MAX_EXP == 16384
int __finitel(long double x)
{
	union ldshape u = { x };
	return (u.i.se & 0x7fff) < 0x7fff;
}
#endif
