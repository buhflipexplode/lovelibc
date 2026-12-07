#include "fromfp_impl.h"

#define F32_SIGN_BIT  (1U << 31)
#define F32_EXP_BIAS  127
#define F32_EXP_MAX   0xff
#define F32_MANT_BITS 23
#define F32_FRAC_MASK ((1U << F32_MANT_BITS) - 1U)

static float fromfp_f32_domain(void)
{
	union { uint32_t i; float f; } u = { 0x7fc00000U };
	errno = EDOM;
	feraiseexcept(FE_INVALID);
	return u.f;
}

static float fromfp_f32_core(float x, int round, unsigned int width,
	int is_signed, int raise_inexact)
{
	union { float f; uint32_t i; } u = { x };
	uint32_t ix = u.i;
	uint32_t sign_bit = ix & F32_SIGN_BIT;
	uint32_t absx = ix & ~F32_SIGN_BIT;
	int sign = (int)(ix >> 31);
	int bexp, re, mant_nonzero, inexact = 0;
	unsigned int w;

	if (absx >= ((uint32_t)F32_EXP_MAX << F32_MANT_BITS) || width == 0)
		return fromfp_f32_domain();
	if (absx == 0)
		return x;

	w = fromfp_clamp_width(width, F32_EXP_BIAS + 1, is_signed);
	bexp = (int)(absx >> F32_MANT_BITS);

	if (bexp < F32_EXP_BIAS) {
		uint32_t frac = absx & F32_FRAC_MASK;
		int eq_half = (bexp == F32_EXP_BIAS - 1 && frac == 0);
		int gt_half = (bexp == F32_EXP_BIAS - 1 && frac != 0);
		inexact = 1;
		if (!fromfp_round_away(round, sign, gt_half, eq_half, 0)) {
			u.i = sign_bit;
			if (raise_inexact)
				feraiseexcept(FE_INEXACT);
			return u.f;
		}
		u.i = sign_bit | ((uint32_t)F32_EXP_BIAS << F32_MANT_BITS);
		re = 0;
		mant_nonzero = 0;
	} else if (bexp < F32_EXP_BIAS + F32_MANT_BITS) {
		int f = F32_MANT_BITS - (bexp - F32_EXP_BIAS);
		uint32_t mask = (1U << f) - 1U;
		uint32_t frac = ix & mask;
		if (frac != 0) {
			uint32_t half = 1U << (f - 1);
			int lsb_odd = (ix & (1U << f)) != 0;
			inexact = 1;
			ix &= ~mask;
			if (fromfp_round_away(round, sign, frac > half, frac == half, lsb_odd))
				ix += 1U << f;
			u.i = ix;
		}
		re = (int)((u.i >> F32_MANT_BITS) & F32_EXP_MAX) - F32_EXP_BIAS;
		mant_nonzero = (u.i & F32_FRAC_MASK) != 0;
	} else {
		re = bexp - F32_EXP_BIAS;
		mant_nonzero = (absx & F32_FRAC_MASK) != 0;
	}

	if (!fromfp_in_range(is_signed, sign, re, w, mant_nonzero))
		return fromfp_f32_domain();
	if (raise_inexact && inexact)
		feraiseexcept(FE_INEXACT);
	return u.f;
}

float fromfpf(float x, int round, unsigned int width) { return fromfp_f32_core(x, round, width, 1, 0); }
float ufromfpf(float x, int round, unsigned int width) { return fromfp_f32_core(x, round, width, 0, 0); }
float fromfpxf(float x, int round, unsigned int width) { return fromfp_f32_core(x, round, width, 1, 1); }
float ufromfpxf(float x, int round, unsigned int width) { return fromfp_f32_core(x, round, width, 0, 1); }
