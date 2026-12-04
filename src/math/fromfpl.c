#include "fromfp_impl.h"

#if LDBL_MANT_DIG == 53 && LDBL_MAX_EXP == 1024

long double fromfpl(long double x, int round, unsigned int width)
{
	return fromfp(x, round, width);
}

long double ufromfpl(long double x, int round, unsigned int width)
{
	return ufromfp(x, round, width);
}

long double fromfpxl(long double x, int round, unsigned int width)
{
	return fromfpx(x, round, width);
}

long double ufromfpxl(long double x, int round, unsigned int width)
{
	return ufromfpx(x, round, width);
}

#elif LDBL_MANT_DIG == 64 && LDBL_MAX_EXP == 16384

static long double fromfp_ld80_domain(void)
{
	union ldshape u;
	u.i.se = 0x7fffU;
	u.i.m = 0xc000000000000000ULL;
	errno = EDOM;
	feraiseexcept(FE_INVALID);
	return u.f;
}

static long double fromfp_ld80_core(long double x, int round, unsigned int width, int is_signed, int raise_inexact)
{
	union ldshape u = { x };
	uint16_t sign_se = u.i.se & 0x8000U;
	int sign = sign_se != 0;
	int bexp = u.i.se & 0x7fffU;
	unsigned int w;
	int inexact = 0;
	int re, has_frac;

	if (bexp == 0x7fff || width == 0)
		return fromfp_ld80_domain();

	if (bexp == 0 && u.i.m == 0)
		return x;

	w = fromfp_clamp_width(width, 16384, is_signed);

	if (bexp < 0x3fff) {
		int half = (bexp == 0x3ffe && (u.i.m << 1) == 0);
		int gt_half = (bexp == 0x3ffe && (u.i.m << 1) != 0);
		inexact = 1;
		if (!fromfp_round_away_lt1(round, sign, half, gt_half)) {
			u.i.se = sign_se;
			u.i.m = 0;
			if (raise_inexact)
				feraiseexcept(FE_INEXACT);
			return u.f;
		}
		u.i.se = sign_se | 0x3fffU;
		u.i.m = 0x8000000000000000ULL;
		re = 0;
		has_frac = 0;
	} else if (bexp < 0x3fff + 63) {
		int f = 63 - (bexp - 0x3fff);
		uint64_t mask = (1ULL << f) - 1ULL;
		uint64_t frac = u.i.m & mask;
		if (frac != 0) {
			uint64_t half = 1ULL << (f - 1);
			int gt_half = frac > half;
			int eq_half = frac == half;
			int lsb_odd = (u.i.m & (1ULL << f)) != 0;
			inexact = 1;
			u.i.m &= ~mask;
			if (fromfp_round_away_frac(round, sign, gt_half, eq_half, lsb_odd)) {
				uint64_t unit = 1ULL << f;
				uint64_t nm = u.i.m + unit;
				if (nm < u.i.m) {
					u.i.m = 0x8000000000000000ULL;
					u.i.se++;
				} else {
					u.i.m = nm;
				}
			}
		}
		re = (u.i.se & 0x7fffU) - 0x3fff;
		has_frac = (u.i.m << 1) != 0;
	} else {
		re = bexp - 0x3fff;
		has_frac = (u.i.m << 1) != 0;
	}

	if (!fromfp_in_range(is_signed, sign, re, w, has_frac))
		return fromfp_ld80_domain();

	if (raise_inexact && inexact)
		feraiseexcept(FE_INEXACT);
	return u.f;
}

long double fromfpl(long double x, int round, unsigned int width)
{
	return fromfp_ld80_core(x, round, width, 1, 0);
}

long double ufromfpl(long double x, int round, unsigned int width)
{
	return fromfp_ld80_core(x, round, width, 0, 0);
}

long double fromfpxl(long double x, int round, unsigned int width)
{
	return fromfp_ld80_core(x, round, width, 1, 1);
}

long double ufromfpxl(long double x, int round, unsigned int width)
{
	return fromfp_ld80_core(x, round, width, 0, 1);
}

#elif LDBL_MANT_DIG == 113 && LDBL_MAX_EXP == 16384

#include <string.h>
#include "f128_soft.h"

static long double call_f128(f128_abi_t (*fn)(f128_abi_t, int, unsigned int), long double x, int round, unsigned int width)
{
	f128_abi_t ax, ar;
	long double res;
	memcpy(&ax, &x, sizeof ax);
	ar = fn(ax, round, width);
	memcpy(&res, &ar, sizeof res);
	return res;
}

long double fromfpl(long double x, int round, unsigned int width)
{
	return call_f128(fromfpf128, x, round, width);
}

long double ufromfpl(long double x, int round, unsigned int width)
{
	return call_f128(ufromfpf128, x, round, width);
}

long double fromfpxl(long double x, int round, unsigned int width)
{
	return call_f128(fromfpxf128, x, round, width);
}

long double ufromfpxl(long double x, int round, unsigned int width)
{
	return call_f128(ufromfpxf128, x, round, width);
}

#endif
