#define _GNU_SOURCE
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include "f128_soft.h"

/*
 * Compatibility entry points for pre-C23 (ISO/IEC TS 18661-1) versioned ABI
 * symbols where fromfp/ufromfp/fromfpx/ufromfpx returned intmax_t/uintmax_t
 * directly rather than the input floating-point type.
 *
 * Clamping width to INTMAX_WIDTH (64) delegates all rounding, domain checks,
 * EDOM, FE_INVALID, and FE_INEXACT side effects to the C23 floating-point
 * implementations. Note that -2^63 (-0x1p63) is exact in binary FP and maps
 * to INTMAX_MIN without invoking out-of-range signed float-to-int casts.
 */

#define FROMFP_INT_MAXW ((unsigned int)(sizeof(intmax_t) * CHAR_BIT))

static inline unsigned int clamp_int_width(unsigned int width)
{
	return width > FROMFP_INT_MAXW ? FROMFP_INT_MAXW : width;
}

static intmax_t f64_to_imax(double r)
{
	if (isnan(r))
		return 0;
	if (r == -0x1p63)
		return INTMAX_MIN;
	return (intmax_t)r;
}

static uintmax_t f64_to_umax(double r)
{
	return (isnan(r) || r == 0.0) ? 0 : (uintmax_t)r;
}

static intmax_t f32_to_imax(float r)
{
	if (isnan(r))
		return 0;
	if (r == -0x1p63f)
		return INTMAX_MIN;
	return (intmax_t)r;
}

static uintmax_t f32_to_umax(float r)
{
	return (isnan(r) || r == 0.0f) ? 0 : (uintmax_t)r;
}

static intmax_t ldbl_to_imax(long double r)
{
	if (isnan(r))
		return 0;
	if (r == -0x1p63L)
		return INTMAX_MIN;
	return (intmax_t)r;
}

static uintmax_t ldbl_to_umax(long double r)
{
	return (isnan(r) || r == 0.0L) ? 0 : (uintmax_t)r;
}

static uint64_t f128_to_mag(f128_u a, int *sign_out, int *valid_out)
{
	int exp;
	uint64_t sig64;

	if (f128_is_nan(a)) {
		*valid_out = 0;
		return 0;
	}
	*valid_out = 1;
	*sign_out = f128_sign(a);
	if (f128_is_zero(a))
		return 0;
	exp = f128_exp(a) - F128_EXP_BIAS;
	if (exp < 0 || exp > 63) {
		*valid_out = 0;
		return 0;
	}
	sig64 = (((a.hi & F128_FRAC_HI) | F128_IMPLICIT) << 15) | (a.lo >> 49);
	return sig64 >> (63 - exp);
}

static intmax_t f128_to_imax(f128_abi_t r)
{
	int sign = 0, valid = 0;
	uint64_t mag = f128_to_mag(f128_from_abi(r), &sign, &valid);
	if (!valid)
		return 0;
	return (intmax_t)(sign ? (0 - mag) : mag);
}

static uintmax_t f128_to_umax(f128_abi_t r)
{
	int sign = 0, valid = 0;
	uint64_t mag = f128_to_mag(f128_from_abi(r), &sign, &valid);
	return valid ? (uintmax_t)mag : 0;
}

#define DEFINE_FROMFP_INT_SET(sfx, fp_t, to_imax, to_umax) \
	intmax_t __fromfp##sfx##_int(fp_t x, int r, unsigned int w) \
	{ return to_imax(fromfp##sfx(x, r, clamp_int_width(w))); } \
	uintmax_t __ufromfp##sfx##_int(fp_t x, int r, unsigned int w) \
	{ return to_umax(ufromfp##sfx(x, r, clamp_int_width(w))); } \
	intmax_t __fromfpx##sfx##_int(fp_t x, int r, unsigned int w) \
	{ return to_imax(fromfpx##sfx(x, r, clamp_int_width(w))); } \
	uintmax_t __ufromfpx##sfx##_int(fp_t x, int r, unsigned int w) \
	{ return to_umax(ufromfpx##sfx(x, r, clamp_int_width(w))); }

DEFINE_FROMFP_INT_SET(, double, f64_to_imax, f64_to_umax)
DEFINE_FROMFP_INT_SET(f, float, f32_to_imax, f32_to_umax)
DEFINE_FROMFP_INT_SET(l, long double, ldbl_to_imax, ldbl_to_umax)
DEFINE_FROMFP_INT_SET(f128, f128_abi_t, f128_to_imax, f128_to_umax)
