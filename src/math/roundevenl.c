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
	uint16_t sign = u.i.se & 0x8000;
	int e = u.i.se & 0x7fff;
	int f;
	uint64_t mask, half, frac, unit;

	if (e >= 0x3fff + 63) {
		if (e == 0x7fff && (u.i.m << 1) != 0)
			return x + x;
		return x;
	}
	if (e < 0x3fff - 1) {
		u.i.se = sign;
		u.i.m = 0;
		return u.f;
	}
	if (e == 0x3fff - 1) {
		if ((u.i.m << 1) == 0) {
			u.i.se = sign;
			u.i.m = 0;
			return u.f;
		}
		u.i.se = sign | 0x3fff;
		u.i.m = 0x8000000000000000ULL;
		return u.f;
	}

	f = 63 - (e - 0x3fff);
	mask = (1ULL << f) - 1;
	half = 1ULL << (f - 1);
	frac = u.i.m & mask;
	if (frac == 0)
		return x;

	unit = 1ULL << f;
	if (frac > half || (frac == half && (u.i.m & unit))) {
		u.i.m &= ~mask;
		uint64_t nm = u.i.m + unit;
		if (nm < u.i.m) {
			u.i.m = 0x8000000000000000ULL;
			u.i.se++;
		} else {
			u.i.m = nm;
		}
	} else {
		u.i.m &= ~mask;
	}
	return u.f;
}
#elif LDBL_MANT_DIG == 113 && LDBL_MAX_EXP == 16384
long double roundevenl(long double x)
{
	union ldshape u = { x };
	uint64_t hi = u.i2.hi;
	uint64_t lo = u.i2.lo;
	uint64_t sign = hi & (1ULL << 63);
	int exp = (int)((hi >> 48) & 0x7fff);
	int f;

	if (exp >= 0x3fff + 112) {
		if (exp == 0x7fff && (((hi & ((1ULL << 48) - 1)) | lo) != 0))
			return x + x;
		return x;
	}
	if (exp < 0x3fff - 1) {
		u.i2.hi = sign;
		u.i2.lo = 0;
		return u.f;
	}
	if (exp == 0x3fff - 1) {
		if (((hi & ((1ULL << 48) - 1)) | lo) == 0) {
			u.i2.hi = sign;
			u.i2.lo = 0;
			return u.f;
		}
		u.i2.hi = sign | (0x3fffULL << 48);
		u.i2.lo = 0;
		return u.f;
	}

	f = 112 - (exp - 0x3fff);
	if (f == 64) {
		uint64_t half = 1ULL << 63;
		if (lo == 0)
			return x;
		if (lo > half || (lo == half && (hi & 1ULL)))
			hi += 1;
		lo = 0;
	} else if (f < 64) {
		uint64_t mask = (1ULL << f) - 1;
		uint64_t half = 1ULL << (f - 1);
		uint64_t frac = lo & mask;
		if (frac == 0)
			return x;
		if (frac > half || (frac == half && (lo & (1ULL << f)))) {
			uint64_t nlo = (lo & ~mask) + (1ULL << f);
			if (nlo < (lo & ~mask))
				hi += 1;
			lo = nlo;
		} else {
			lo &= ~mask;
		}
	} else {
		int fh = f - 64;
		uint64_t mask_hi = (1ULL << fh) - 1;
		uint64_t half_hi = 1ULL << (fh - 1);
		uint64_t frac_hi = hi & mask_hi;
		int gt_half, eq_half;
		if (frac_hi == 0 && lo == 0)
			return x;
		gt_half = (frac_hi > half_hi) || (frac_hi == half_hi && lo != 0);
		eq_half = (frac_hi == half_hi && lo == 0);
		if (gt_half || (eq_half && (hi & (1ULL << fh))))
			hi += 1ULL << fh;
		hi &= ~mask_hi;
		lo = 0;
	}

	u.i2.hi = hi;
	u.i2.lo = lo;
	return u.f;
}
#endif
