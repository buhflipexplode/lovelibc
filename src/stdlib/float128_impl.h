#ifndef FLOAT128_IMPL_H
#define FLOAT128_IMPL_H

#include <endian.h>
#include <fenv.h>
#include <langinfo.h>
#include <locale.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*
 * Shared IEEE-754 binary128 bit-packing and base-10^9 multiprecision constants
 * for strtof128 and strfromf128.
 *
 * Binary128 layout in (hi, lo):
 *   hi[63]    : sign bit
 *   hi[62:48] : 15-bit biased exponent (bias 16383, 0x7fff = Inf/NaN)
 *   hi[47:0]  : upper 48 fraction bits (implicit 1 at bit 48)
 *   lo[63:0]  : lower 64 fraction bits (112 fraction bits, 113-bit precision)
 *
 * Decimal multiprecision radix:
 *   Each uint32_t limb holds 9 decimal digits in [0, 10^9 - 1]. Because
 *   10^9 * 2^29 < 2^59 < 2^64 and 2^9 divides 10^9 = 5^9 * 2^9, limb arrays
 *   can shift left by up to 29 bits or right by up to 9 bits per pass using
 *   exact 64-bit / 32-bit integer arithmetic.
 */

#define F128_EXP_BIAS        16383
#define F128_EXP_MAX         0x7fff
#define F128_MAX_EXP         16383
#define F128_MIN_NORMAL_EXP  (-16382)
#define F128_MANT_DIG        113
#define F128_MANT_BITS       112
#define F128_HI_FRAC_BITS    48

#define F128_SIGN_BIT        (UINT64_C(1) << 63)
#define F128_IMPLICIT        (UINT64_C(1) << F128_HI_FRAC_BITS)
#define F128_CARRY_BIT       (UINT64_C(1) << (F128_HI_FRAC_BITS + 1))
#define F128_FRAC_HI         ((UINT64_C(1) << F128_HI_FRAC_BITS) - 1)
#define F128_INF_HI          UINT64_C(0x7fff000000000000)
#define F128_NAN_HI          UINT64_C(0x7fff800000000000)
#define F128_MAX_HI          UINT64_C(0x7ffeffffffffffff)

#define DEC_RADIX            1000000000U
#define DEC_HALF_RADIX       500000000U
#define DEC_LIMB_DIGITS      9

union f128_bits {
	_Float128 f;
	uint64_t w[2];
};

static inline _Float128 f128_pack(uint64_t hi, uint64_t lo)
{
	union f128_bits u;
#if __BYTE_ORDER == __LITTLE_ENDIAN
	u.w[0] = lo;
	u.w[1] = hi;
#else
	u.w[0] = hi;
	u.w[1] = lo;
#endif
	return u.f;
}

static inline void f128_unpack(_Float128 f, uint64_t *hi, uint64_t *lo)
{
	union f128_bits u = { f };
#if __BYTE_ORDER == __LITTLE_ENDIAN
	*lo = u.w[0];
	*hi = u.w[1];
#else
	*hi = u.w[0];
	*lo = u.w[1];
#endif
}

static inline _Float128 f128_zero(int sign)
{
	return f128_pack(sign ? F128_SIGN_BIT : 0, 0);
}

static inline _Float128 f128_inf(int sign)
{
	return f128_pack((sign ? F128_SIGN_BIT : 0) | F128_INF_HI, 0);
}

static inline _Float128 f128_max_finite(int sign)
{
	return f128_pack((sign ? F128_SIGN_BIT : 0) | F128_MAX_HI, ~UINT64_C(0));
}

static inline _Float128 f128_nan(int sign)
{
	return f128_pack((sign ? F128_SIGN_BIT : 0) | F128_NAN_HI, 0);
}

static inline _Float128 f128_overflow_val(int rmode, int sign)
{
	if (rmode == FE_TOWARDZERO || (rmode == FE_DOWNWARD && !sign) ||
	    (rmode == FE_UPWARD && sign))
		return f128_max_finite(sign);
	return f128_inf(sign);
}

static inline int f128_round_up(int rmode, int sign, int lsb,
	int half_cmp, int rem_nonzero)
{
	switch (rmode) {
	case FE_UPWARD:
		return !sign && rem_nonzero;
	case FE_DOWNWARD:
		return sign && rem_nonzero;
	case FE_TOWARDZERO:
		return 0;
	case FE_TONEAREST:
	default:
		return half_cmp > 0 || (half_cmp == 0 && lsb);
	}
}

static inline void f128_get_radix(locale_t loc, const char **dp, size_t *dplen)
{
	const char *ldp = (loc && loc != LC_GLOBAL_LOCALE)
		? nl_langinfo_l(RADIXCHAR, loc)
		: nl_langinfo(RADIXCHAR);
	if (ldp && *ldp) {
		*dp = ldp;
		*dplen = strlen(ldp);
	} else {
		*dp = ".";
		*dplen = 1;
	}
}

#endif
