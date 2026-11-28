#include "libm.h"

double roundeven(double x)
{
	union { double f; uint64_t i; } u = { x };
	uint64_t ix = u.i;
	uint64_t sign = ix & (1ULL << 63);
	uint64_t absx = ix & ~(1ULL << 63);
	int exp = (int)(absx >> 52);
	int f;
	uint64_t mask, half, frac;

	if (exp >= 0x3ff + 52) {
		if (absx > (0x7ffULL << 52))
			return x + x;
		return x;
	}
	if (exp < 0x3ff - 1) {
		u.i = sign;
		return u.f;
	}
	if (exp == 0x3ff - 1) {
		if ((absx & ((1ULL << 52) - 1)) == 0) {
			u.i = sign;
			return u.f;
		}
		u.i = sign | (0x3ffULL << 52);
		return u.f;
	}

	f = 52 - (exp - 0x3ff);
	mask = (1ULL << f) - 1;
	half = 1ULL << (f - 1);
	frac = ix & mask;
	if (frac == 0)
		return x;

	if (frac > half || (frac == half && (ix & (1ULL << f))))
		ix += 1ULL << f;
	ix &= ~mask;
	u.i = ix;
	return u.f;
}
