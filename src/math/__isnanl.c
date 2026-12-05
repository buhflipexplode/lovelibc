#include "libm.h"
#include "libc.h"

#if LDBL_MANT_DIG == 53 && LDBL_MAX_EXP == 1024
int __isnanl(long double x)
{
	return __isnan(x);
}
#elif LDBL_MANT_DIG == 64 && LDBL_MAX_EXP == 16384
int __isnanl(long double x)
{
	union ldshape u = { x };
	int e = u.i.se & 0x7fff;
	int msb = u.i.m >> 63;
	if (e == 0)
		return 0;
	if (!msb)
		return 1;
	return e == 0x7fff && (u.i.m << 1) != 0;
}
#elif LDBL_MANT_DIG == 113 && LDBL_MAX_EXP == 16384
int __isnanl(long double x)
{
	union ldshape u = { x };
	int e = u.i.se & 0x7fff;
	u.i.se = 0;
	return e == 0x7fff && (u.i2.lo | u.i2.hi) != 0;
}
#endif

weak_alias(__isnanl, isnanl);
