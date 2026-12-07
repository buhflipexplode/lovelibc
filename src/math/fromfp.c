#include "fromfp_impl.h"

#define F64_SIGN_BIT  (UINT64_C(1) << 63)
#define F64_EXP_BIAS  1023
#define F64_EXP_MAX   0x7ff
#define F64_MANT_BITS 52
#define F64_FRAC_MASK ((UINT64_C(1) << F64_MANT_BITS) - 1)

static double fromfp_f64_domain(void)
{
	union { uint64_t i; double f; } u = { UINT64_C(0x7ff8000000000000) };
	errno = EDOM;
	feraiseexcept(FE_INVALID);
	return u.f;
}

static double fromfp_f64_core(double x, int round, unsigned int width,
	int is_signed, int raise_inexact)
{
	union { double f; uint64_t i; } u = { x };
	uint64_t ix = u.i;
	uint64_t sign_bit = ix & F64_SIGN_BIT;
	uint64_t absx = ix & ~F64_SIGN_BIT;
	int sign = (int)(ix >> 63);
	int bexp, re, mant_nonzero, inexact = 0;
	unsigned int w;

	if (absx >= ((uint64_t)F64_EXP_MAX << F64_MANT_BITS) || width == 0)
		return fromfp_f64_domain();
	if (absx == 0)
		return x;

	w = fromfp_clamp_width(width, F64_EXP_BIAS + 1, is_signed);
	bexp = (int)(absx >> F64_MANT_BITS);

	if (bexp < F64_EXP_BIAS) {
		uint64_t frac = absx & F64_FRAC_MASK;
		int eq_half = (bexp == F64_EXP_BIAS - 1 && frac == 0);
		int gt_half = (bexp == F64_EXP_BIAS - 1 && frac != 0);
		inexact = 1;
		if (!fromfp_round_away(round, sign, gt_half, eq_half, 0)) {
			u.i = sign_bit;
			if (raise_inexact)
				feraiseexcept(FE_INEXACT);
			return u.f;
		}
		u.i = sign_bit | ((uint64_t)F64_EXP_BIAS << F64_MANT_BITS);
		re = 0;
		mant_nonzero = 0;
	} else if (bexp < F64_EXP_BIAS + F64_MANT_BITS) {
		int f = F64_MANT_BITS - (bexp - F64_EXP_BIAS);
		uint64_t mask = (UINT64_C(1) << f) - 1;
		uint64_t frac = ix & mask;
		if (frac != 0) {
			uint64_t half = UINT64_C(1) << (f - 1);
			int lsb_odd = (ix & (UINT64_C(1) << f)) != 0;
			inexact = 1;
			ix &= ~mask;
			if (fromfp_round_away(round, sign, frac > half, frac == half, lsb_odd))
				ix += UINT64_C(1) << f;
			u.i = ix;
		}
		re = (int)((u.i >> F64_MANT_BITS) & F64_EXP_MAX) - F64_EXP_BIAS;
		mant_nonzero = (u.i & F64_FRAC_MASK) != 0;
	} else {
		re = bexp - F64_EXP_BIAS;
		mant_nonzero = (absx & F64_FRAC_MASK) != 0;
	}

	if (!fromfp_in_range(is_signed, sign, re, w, mant_nonzero))
		return fromfp_f64_domain();
	if (raise_inexact && inexact)
		feraiseexcept(FE_INEXACT);
	return u.f;
}

double fromfp(double x, int round, unsigned int width) { return fromfp_f64_core(x, round, width, 1, 0); }
double ufromfp(double x, int round, unsigned int width) { return fromfp_f64_core(x, round, width, 0, 0); }
double fromfpx(double x, int round, unsigned int width) { return fromfp_f64_core(x, round, width, 1, 1); }
double ufromfpx(double x, int round, unsigned int width) { return fromfp_f64_core(x, round, width, 0, 1); }
