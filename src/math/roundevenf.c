#include "libm.h"

float roundevenf(float x)
{
	union { float f; uint32_t i; } u = { x };
	uint32_t ix = u.i;
	uint32_t sign = ix & (1U << 31);
	uint32_t absx = ix & ~(1U << 31);
	int exp = (int)(absx >> 23);
	int f;
	uint32_t mask, half, frac;

	if (exp >= 0x7f + 23) {
		if (absx > (0xffU << 23))
			return x + x;
		return x;
	}
	if (exp < 0x7f - 1) {
		u.i = sign;
		return u.f;
	}
	if (exp == 0x7f - 1) {
		if ((absx & ((1U << 23) - 1)) == 0) {
			u.i = sign;
			return u.f;
		}
		u.i = sign | (0x7fU << 23);
		return u.f;
	}

	f = 23 - (exp - 0x7f);
	mask = (1U << f) - 1;
	half = 1U << (f - 1);
	frac = ix & mask;
	if (frac == 0)
		return x;

	if (frac > half || (frac == half && (ix & (1U << f))))
		ix += 1U << f;
	ix &= ~mask;
	u.i = ix;
	return u.f;
}
