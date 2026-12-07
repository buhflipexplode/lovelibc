#include "fromfp_impl.h"

#if LDBL_MANT_DIG == 53 && LDBL_MAX_EXP == 1024

long double fromfpl(long double x, int round, unsigned int width) { return fromfp(x, round, width); }
long double ufromfpl(long double x, int round, unsigned int width) { return ufromfp(x, round, width); }
long double fromfpxl(long double x, int round, unsigned int width) { return fromfpx(x, round, width); }
long double ufromfpxl(long double x, int round, unsigned int width) { return ufromfpx(x, round, width); }

#elif LDBL_MANT_DIG == 64 && LDBL_MAX_EXP == 16384

#define LD80_SIGN_BIT 0x8000U
#define LD80_EXP_BIAS 0x3fff
#define LD80_EXP_MAX  0x7fff
#define LD80_INT_BIT  (UINT64_C(1) << 63)

static long double fromfp_ld80_domain(void)
{
	union ldshape u = { 0 };
	u.i.se = LD80_EXP_MAX;
	u.i.m = UINT64_C(0xc000000000000000);
	errno = EDOM;
	feraiseexcept(FE_INVALID);
	return u.f;
}

static long double fromfp_ld80_core(long double x, int round, unsigned int width,
	int is_signed, int raise_inexact)
{
	union ldshape u = { x };
	uint16_t sign_se = u.i.se & LD80_SIGN_BIT;
	int sign = sign_se != 0;
	int bexp = u.i.se & LD80_EXP_MAX;
	int re, mant_nonzero, inexact = 0;
	unsigned int w;

	if (bexp == LD80_EXP_MAX || width == 0)
		return fromfp_ld80_domain();
	if (bexp == 0 && u.i.m == 0)
		return x;

	w = fromfp_clamp_width(width, LD80_EXP_BIAS + 1, is_signed);

	if (bexp < LD80_EXP_BIAS) {
		int eq_half = (bexp == LD80_EXP_BIAS - 1 && (u.i.m << 1) == 0);
		int gt_half = (bexp == LD80_EXP_BIAS - 1 && (u.i.m << 1) != 0);
		inexact = 1;
		if (!fromfp_round_away(round, sign, gt_half, eq_half, 0)) {
			u.i.se = sign_se;
			u.i.m = 0;
			if (raise_inexact)
				feraiseexcept(FE_INEXACT);
			return u.f;
		}
		u.i.se = sign_se | LD80_EXP_BIAS;
		u.i.m = LD80_INT_BIT;
		re = 0;
		mant_nonzero = 0;
	} else if (bexp < LD80_EXP_BIAS + 63) {
		int f = 63 - (bexp - LD80_EXP_BIAS);
		uint64_t mask = (UINT64_C(1) << f) - 1;
		uint64_t frac = u.i.m & mask;
		if (frac != 0) {
			uint64_t half = UINT64_C(1) << (f - 1);
			int lsb_odd = (u.i.m & (UINT64_C(1) << f)) != 0;
			inexact = 1;
			u.i.m &= ~mask;
			if (fromfp_round_away(round, sign, frac > half, frac == half, lsb_odd)) {
				uint64_t nm = u.i.m + (UINT64_C(1) << f);
				if (nm < u.i.m) {
					u.i.m = LD80_INT_BIT;
					u.i.se++;
				} else {
					u.i.m = nm;
				}
			}
		}
		re = (u.i.se & LD80_EXP_MAX) - LD80_EXP_BIAS;
		mant_nonzero = (u.i.m << 1) != 0;
	} else {
		re = bexp - LD80_EXP_BIAS;
		mant_nonzero = (u.i.m << 1) != 0;
	}

	if (!fromfp_in_range(is_signed, sign, re, w, mant_nonzero))
		return fromfp_ld80_domain();
	if (raise_inexact && inexact)
		feraiseexcept(FE_INEXACT);
	return u.f;
}

long double fromfpl(long double x, int round, unsigned int width) { return fromfp_ld80_core(x, round, width, 1, 0); }
long double ufromfpl(long double x, int round, unsigned int width) { return fromfp_ld80_core(x, round, width, 0, 0); }
long double fromfpxl(long double x, int round, unsigned int width) { return fromfp_ld80_core(x, round, width, 1, 1); }
long double ufromfpxl(long double x, int round, unsigned int width) { return fromfp_ld80_core(x, round, width, 0, 1); }

#elif LDBL_MANT_DIG == 113 && LDBL_MAX_EXP == 16384

#include <string.h>
#include "f128_soft.h"

/*
 * On binary128 long double targets (e.g. AArch64), long double and _Float128
 * share the identical 16-byte IEEE-754 layout while remaining distinct C types
 * on compilers with built-in _Float128; bit-copy via memcpy avoids redundant
 * type-conversion libcalls.
 */
static long double call_f128(f128_abi_t (*fn)(f128_abi_t, int, unsigned int),
	long double x, int round, unsigned int width)
{
	f128_abi_t ax, ar;
	long double res;
	memcpy(&ax, &x, sizeof ax);
	ar = fn(ax, round, width);
	memcpy(&res, &ar, sizeof res);
	return res;
}

long double fromfpl(long double x, int round, unsigned int width) { return call_f128(fromfpf128, x, round, width); }
long double ufromfpl(long double x, int round, unsigned int width) { return call_f128(ufromfpf128, x, round, width); }
long double fromfpxl(long double x, int round, unsigned int width) { return call_f128(fromfpxf128, x, round, width); }
long double ufromfpxl(long double x, int round, unsigned int width) { return call_f128(ufromfpxf128, x, round, width); }

#endif
