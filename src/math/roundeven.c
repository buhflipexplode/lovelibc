#include "libm.h"

/*
 * C23 roundeven: round to nearest integral value with halfway cases rounded
 * to even, independent of the dynamic rounding mode and silent on FE_INEXACT.
 */
double roundeven(double x)
{
	union { double f; uint64_t i; } u = { x };
	uint64_t ix = u.i;
	uint64_t sign = ix & (UINT64_C(1) << 63);
	uint64_t absx = ix & ~(UINT64_C(1) << 63);
	int exp = (int)(absx >> 52);
	int f;
	uint64_t mask, half, frac;

	if (exp >= 0x3ff + 52)
		return absx > (UINT64_C(0x7ff) << 52) ? x + x : x;
	if (exp < 0x3ff - 1) {
		u.i = sign;
		return u.f;
	}
	if (exp == 0x3ff - 1) {
		/* 0.5 rounds to even 0.0; (0.5, 1.0) rounds to 1.0 */
		u.i = (absx & ((UINT64_C(1) << 52) - 1)) == 0
			? sign : (sign | (UINT64_C(0x3ff) << 52));
		return u.f;
	}

	f = 52 - (exp - 0x3ff);
	mask = (UINT64_C(1) << f) - 1;
	half = UINT64_C(1) << (f - 1);
	frac = ix & mask;
	if (frac == 0)
		return x;

	if (frac > half || (frac == half && (ix & (UINT64_C(1) << f))))
		ix += UINT64_C(1) << f;
	u.i = ix & ~mask;
	return u.f;
}
