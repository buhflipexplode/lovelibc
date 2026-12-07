#ifndef FLOAT128_IMPL_H
#define FLOAT128_IMPL_H

#include <fenv.h>
#include <stdint.h>
#include <stdlib.h>

#define F128_EXP_BIAS    16383
#define F128_EXP_MAX     0x7fff
#define F128_MANT_DIG    113
#define F128_SIGN_BIT    (1ULL << 63)
#define F128_IMPLICIT    (1ULL << 48)
#define F128_FRAC_HI     ((1ULL << 48) - 1)
#define F128_NAN_HI      0x7fff800000000000ULL
#define F128_INF_HI      0x7fff000000000000ULL
#define F128_MAX_HI      0x7ffeffffffffffffULL

union f128_bits {
	_Float128 f;
	uint64_t w[2];
};

static inline _Float128 f128_pack(uint64_t hi, uint64_t lo)
{
	union f128_bits u;
#if __BYTE_ORDER == 1234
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
	union f128_bits u;
	u.f = f;
#if __BYTE_ORDER == 1234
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

#endif
