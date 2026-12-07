#include "libm.h"

#if LDBL_MANT_DIG == 53 && LDBL_MAX_EXP == 1024
long double roundevenl(long double x)
{
	return roundeven(x);
}
#elif LDBL_MANT_DIG == 64 && LDBL_MAX_EXP == 16384
long double roundevenl(long double x)
{
	union ldshape u = { x };
	uint16_t sign = u.i.se & 0x8000U;
	int e = u.i.se & 0x7fff;
	int f;
	uint64_t mask, half, frac, unit;

	if (e >= 0x3fff + 63)
		return (e == 0x7fff && (u.i.m << 1) != 0) ? x + x : x;
	if (e < 0x3fff - 1) {
		u.i.se = sign;
		u.i.m = 0;
		return u.f;
	}
	if (e == 0x3fff - 1) {
		if ((u.i.m << 1) == 0) {
			u.i.se = sign;
			u.i.m = 0;
		} else {
			u.i.se = sign | 0x3fffU;
			u.i.m = UINT64_C(0x8000000000000000);
		}
		return u.f;
	}

	f = 63 - (e - 0x3fff);
	mask = (UINT64_C(1) << f) - 1;
	half = UINT64_C(1) << (f - 1);
	frac = u.i.m & mask;
	if (frac == 0)
		return x;

	unit = UINT64_C(1) << f;
	u.i.m &= ~mask;
	if (frac > half || (frac == half && (u.i.m & unit))) {
		uint64_t nm = u.i.m + unit;
		if (nm < u.i.m) {
			u.i.m = UINT64_C(0x8000000000000000);
			u.i.se++;
		} else {
			u.i.m = nm;
		}
	}
	return u.f;
}
#elif LDBL_MANT_DIG == 113 && LDBL_MAX_EXP == 16384
#include "f128_soft.h"
long double roundevenl(long double x)
{
	return __f128_to_ld80(__f128_roundeven(__f128_from_ld80(x)));
}
#endif
