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
	return f128_to_abi(__f128_roundeven(f128_from_abi(x)));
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

/*
 * Convert binary128 to signed integer of width (max_bits + 1) using
 * round-halfway-away-from-zero. Raises FE_INVALID + EDOM if NaN, Inf,
 * or outside [-2^max_bits, 2^max_bits - 1].
 */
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

	/* Positive max is 2^max_bits - 1; negative min is exactly -2^max_bits */
	if (e > max_bits || (e == max_bits && (!sign || (ah & F128_FRAC_HI) || al))) {
		feraiseexcept(FE_INVALID);
		errno = EDOM;
		return min_val;
	}
	if (e == max_bits)
		return min_val;

	if (e <= F128_HI_FRAC_BITS)
		mag = ah >> (F128_HI_FRAC_BITS - e);
	else
		mag = (ah << (e - F128_HI_FRAC_BITS)) | (al >> (F128_MANT_BITS - e));

	return sign ? -(long long)mag : (long long)mag;
}

long lroundf128(f128_abi_t x)
{
	return (long)f128_to_signed_round(f128_from_abi(x),
		(int)(sizeof(long) * CHAR_BIT - 1), (long long)LONG_MIN);
}

long long llroundf128(f128_abi_t x)
{
	return f128_to_signed_round(f128_from_abi(x),
		(int)(sizeof(long long) * CHAR_BIT - 1), LLONG_MIN);
}

f128_abi_t sqrtf128(f128_abi_t x)
{
	return f128_to_abi(__f128_sqrt(f128_from_abi(x)));
}

f128_abi_t fmaf128(f128_abi_t x, f128_abi_t y, f128_abi_t z)
{
	return f128_to_abi(__f128_fma(f128_from_abi(x), f128_from_abi(y), f128_from_abi(z)));
}
