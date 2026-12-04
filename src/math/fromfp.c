#include "fromfp_impl.h"

static double fromfp_f64_domain(void)
{
	union { uint64_t i; double f; } u = { 0x7ff8000000000000ULL };
	errno = EDOM;
	feraiseexcept(FE_INVALID);
	return u.f;
}

static double fromfp_f64_core(double x, int round, unsigned int width, int is_signed, int raise_inexact)
{
	union { double f; uint64_t i; } u = { x };
	uint64_t ix = u.i;
	uint64_t sign_bit = ix & (1ULL << 63);
	uint64_t absx = ix & ~(1ULL << 63);
	int sign = (int)(ix >> 63);
	int bexp;
	unsigned int w;
	int inexact = 0;
	int re, has_frac;

	if (absx >= (0x7ffULL << 52) || width == 0)
		return fromfp_f64_domain();

	if (absx == 0)
		return x;

	w = fromfp_clamp_width(width, 1024, is_signed);
	bexp = (int)(absx >> 52);

	if (bexp < 1023) {
		uint64_t frac_all = absx & ((1ULL << 52) - 1ULL);
		int half = (bexp == 1022 && frac_all == 0);
		int gt_half = (bexp == 1022 && frac_all != 0);
		inexact = 1;
		if (!fromfp_round_away_lt1(round, sign, half, gt_half)) {
			u.i = sign_bit;
			if (raise_inexact)
				feraiseexcept(FE_INEXACT);
			return u.f;
		}
		u.i = sign_bit | (1023ULL << 52);
		re = 0;
		has_frac = 0;
	} else if (bexp < 1023 + 52) {
		int f = 52 - (bexp - 1023);
		uint64_t mask = (1ULL << f) - 1ULL;
		uint64_t half_bit = 1ULL << (f - 1);
		uint64_t frac = ix & mask;
		if (frac != 0) {
			int gt_half = frac > half_bit;
			int eq_half = frac == half_bit;
			int lsb_odd = (ix & (1ULL << f)) != 0;
			inexact = 1;
			ix &= ~mask;
			if (fromfp_round_away_frac(round, sign, gt_half, eq_half, lsb_odd))
				ix += (1ULL << f);
			u.i = ix;
		}
		re = (int)((u.i >> 52) & 0x7ffULL) - 1023;
		has_frac = (u.i & ((1ULL << 52) - 1ULL)) != 0;
	} else {
		re = bexp - 1023;
		has_frac = (absx & ((1ULL << 52) - 1ULL)) != 0;
	}

	if (!fromfp_in_range(is_signed, sign, re, w, has_frac))
		return fromfp_f64_domain();

	if (raise_inexact && inexact)
		feraiseexcept(FE_INEXACT);
	return u.f;
}

double fromfp(double x, int round, unsigned int width)
{
	return fromfp_f64_core(x, round, width, 1, 0);
}

double ufromfp(double x, int round, unsigned int width)
{
	return fromfp_f64_core(x, round, width, 0, 0);
}

double fromfpx(double x, int round, unsigned int width)
{
	return fromfp_f64_core(x, round, width, 1, 1);
}

double ufromfpx(double x, int round, unsigned int width)
{
	return fromfp_f64_core(x, round, width, 0, 1);
}
