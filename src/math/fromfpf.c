#include "fromfp_impl.h"

static float fromfp_f32_domain(void)
{
	union { uint32_t i; float f; } u = { 0x7fc00000U };
	errno = EDOM;
	feraiseexcept(FE_INVALID);
	return u.f;
}

static float fromfp_f32_core(float x, int round, unsigned int width, int is_signed, int raise_inexact)
{
	union { float f; uint32_t i; } u = { x };
	uint32_t ix = u.i;
	uint32_t sign_bit = ix & 0x80000000U;
	uint32_t absx = ix & 0x7fffffffU;
	int sign = (int)(ix >> 31);
	int bexp;
	unsigned int w;
	int inexact = 0;
	int re, has_frac;

	if (absx >= 0x7f800000U || width == 0)
		return fromfp_f32_domain();

	if (absx == 0)
		return x;

	w = fromfp_clamp_width(width, 128, is_signed);
	bexp = (int)(absx >> 23);

	if (bexp < 127) {
		int half = (bexp == 126 && (absx & 0x7fffffU) == 0);
		int gt_half = (bexp == 126 && (absx & 0x7fffffU) != 0);
		inexact = 1;
		if (!fromfp_round_away_lt1(round, sign, half, gt_half)) {
			u.i = sign_bit;
			if (raise_inexact)
				feraiseexcept(FE_INEXACT);
			return u.f;
		}
		u.i = sign_bit | (127U << 23);
		re = 0;
		has_frac = 0;
	} else if (bexp < 127 + 23) {
		int f = 23 - (bexp - 127);
		uint32_t mask = (1U << f) - 1U;
		uint32_t half_bit = 1U << (f - 1);
		uint32_t frac = ix & mask;
		if (frac != 0) {
			int gt_half = frac > half_bit;
			int eq_half = frac == half_bit;
			int lsb_odd = (ix & (1U << f)) != 0;
			inexact = 1;
			ix &= ~mask;
			if (fromfp_round_away_frac(round, sign, gt_half, eq_half, lsb_odd))
				ix += (1U << f);
			u.i = ix;
		}
		re = (int)((u.i >> 23) & 0xffU) - 127;
		has_frac = (u.i & 0x7fffffU) != 0;
	} else {
		re = bexp - 127;
		has_frac = (absx & 0x7fffffU) != 0;
	}

	if (!fromfp_in_range(is_signed, sign, re, w, has_frac))
		return fromfp_f32_domain();

	if (raise_inexact && inexact)
		feraiseexcept(FE_INEXACT);
	return u.f;
}

float fromfpf(float x, int round, unsigned int width)
{
	return fromfp_f32_core(x, round, width, 1, 0);
}

float ufromfpf(float x, int round, unsigned int width)
{
	return fromfp_f32_core(x, round, width, 0, 0);
}

float fromfpxf(float x, int round, unsigned int width)
{
	return fromfp_f32_core(x, round, width, 1, 1);
}

float ufromfpxf(float x, int round, unsigned int width)
{
	return fromfp_f32_core(x, round, width, 0, 1);
}
