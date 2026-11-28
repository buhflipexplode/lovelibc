#include <limits.h>
#include "f128_soft.h"

f128_abi_t fabsf128(f128_abi_t x)
{
	return f128_to_abi(f128_abs(f128_from_abi(x)));
}

f128_abi_t copysignf128(f128_abi_t x, f128_abi_t y)
{
	return f128_to_abi(f128_copysign(f128_from_abi(x), f128_from_abi(y)));
}

f128_abi_t ceilf128(f128_abi_t x)
{
	return f128_to_abi(__f128_ceil(f128_from_abi(x)));
}

f128_abi_t floorf128(f128_abi_t x)
{
	return f128_to_abi(__f128_floor(f128_from_abi(x)));
}

f128_abi_t truncf128(f128_abi_t x)
{
	return f128_to_abi(__f128_trunc(f128_from_abi(x)));
}

f128_abi_t roundf128(f128_abi_t x)
{
	return f128_to_abi(__f128_round(f128_from_abi(x)));
}

f128_abi_t roundevenf128(f128_abi_t x)
{
	f128_u a = f128_from_abi(x);
	int sign = f128_sign(a);
	int exp = f128_exp(a);
	int f;

	if (exp >= F128_EXP_BIAS + 112) {
		if (f128_is_snan(a)) {
			feraiseexcept(FE_INVALID);
			return f128_to_abi(f128_quiet_nan(a));
		}
		return x;
	}
	if (exp < F128_EXP_BIAS - 1)
		return f128_to_abi(f128_zero(sign));
	if (exp == F128_EXP_BIAS - 1) {
		if (((a.hi & F128_FRAC_HI) | a.lo) == 0)
			return f128_to_abi(f128_zero(sign));
		return f128_to_abi(f128_one(sign));
	}

	f = 112 - (exp - F128_EXP_BIAS);
	if (f == 64) {
		uint64_t half = 1ULL << 63;
		if (a.lo == 0)
			return x;
		if (a.lo > half || (a.lo == half && (a.hi & 1ULL)))
			a.hi += 1;
		a.lo = 0;
	} else if (f < 64) {
		uint64_t mask = (1ULL << f) - 1;
		uint64_t half = 1ULL << (f - 1);
		uint64_t frac = a.lo & mask;
		if (frac == 0)
			return x;
		if (frac > half || (frac == half && (a.lo & (1ULL << f)))) {
			uint64_t nlo = (a.lo & ~mask) + (1ULL << f);
			if (nlo < (a.lo & ~mask))
				a.hi += 1;
			a.lo = nlo;
		} else {
			a.lo &= ~mask;
		}
	} else {
		int fh = f - 64;
		uint64_t mask_hi = (1ULL << fh) - 1;
		uint64_t half_hi = 1ULL << (fh - 1);
		uint64_t frac_hi = a.hi & mask_hi;
		int gt_half, eq_half;
		if (frac_hi == 0 && a.lo == 0)
			return x;
		gt_half = (frac_hi > half_hi) || (frac_hi == half_hi && a.lo != 0);
		eq_half = (frac_hi == half_hi && a.lo == 0);
		if (gt_half || (eq_half && (a.hi & (1ULL << fh))))
			a.hi += 1ULL << fh;
		a.hi &= ~mask_hi;
		a.lo = 0;
	}

	return f128_to_abi(a);
}

f128_abi_t fmodf128(f128_abi_t x, f128_abi_t y)
{
	return f128_to_abi(__f128_fmod(f128_from_abi(x), f128_from_abi(y)));
}

f128_abi_t frexpf128(f128_abi_t x, int *eptr)
{
	return f128_to_abi(__f128_frexp(f128_from_abi(x), eptr));
}

f128_abi_t ldexpf128(f128_abi_t x, int exp)
{
	return f128_to_abi(__f128_ldexp(f128_from_abi(x), exp));
}

f128_abi_t modff128(f128_abi_t x, f128_abi_t *iptr)
{
	f128_u ip, frac;
	frac = __f128_modf(f128_from_abi(x), &ip);
	*iptr = f128_to_abi(ip);
	return f128_to_abi(frac);
}

static long long f128_to_signed_round(f128_u a, int max_bits, long long min_val)
{
	f128_u r;
	int sign;
	int32_t e;
	uint64_t ah, al, mag;

	if (!f128_is_finite(a)) {
		feraiseexcept(FE_INVALID);
		errno = EDOM;
		return min_val;
	}
	r = __f128_round(a);
	if (f128_is_zero(r))
		return 0;
	sign = f128_sign(r);
	e = f128_exp(r) - F128_EXP_BIAS;
	ah = (r.hi & F128_FRAC_HI) | F128_IMPLICIT;
	al = r.lo;

	if (e > max_bits || (e == max_bits && (!sign || (ah & F128_FRAC_HI) || al))) {
		feraiseexcept(FE_INVALID);
		errno = EDOM;
		return min_val;
	}
	if (e == max_bits && sign)
		return min_val;

	if (e <= 48)
		mag = ah >> (48 - e);
	else
		mag = (ah << (e - 48)) | (al >> (112 - e));

	return sign ? -(long long)mag : (long long)mag;
}

long lroundf128(f128_abi_t x)
{
	return (long)f128_to_signed_round(f128_from_abi(x),
		(int)(sizeof(long) * 8 - 1), (long long)LONG_MIN);
}

long long llroundf128(f128_abi_t x)
{
	return f128_to_signed_round(f128_from_abi(x),
		(int)(sizeof(long long) * 8 - 1), LLONG_MIN);
}

f128_abi_t sqrtf128(f128_abi_t x)
{
	return f128_to_abi(__f128_sqrt(f128_from_abi(x)));
}

f128_abi_t fmaf128(f128_abi_t x, f128_abi_t y, f128_abi_t z)
{
	return f128_to_abi(__f128_fma(f128_from_abi(x), f128_from_abi(y), f128_from_abi(z)));
}
