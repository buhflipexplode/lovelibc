#define _GNU_SOURCE
#include <math.h>
#include <stdint.h>
#include "f128_soft.h"

#define FROMFP_INT_MAXW ((unsigned int)(sizeof(intmax_t) * 8))

static unsigned int clamp_int_width(unsigned int width)
{
	return width > FROMFP_INT_MAXW ? FROMFP_INT_MAXW : width;
}

static intmax_t f64_to_imax(double r)
{
	if (isnan(r)) return 0;
	if (r == -9223372036854775808.0) return INTMAX_MIN;
	return (intmax_t)r;
}

static uintmax_t f64_to_umax(double r)
{
	if (isnan(r) || r == 0.0) return 0;
	return (uintmax_t)r;
}

static intmax_t f32_to_imax(float r)
{
	if (isnan(r)) return 0;
	if (r == -9223372036854775808.0f) return INTMAX_MIN;
	return (intmax_t)r;
}

static uintmax_t f32_to_umax(float r)
{
	if (isnan(r) || r == 0.0f) return 0;
	return (uintmax_t)r;
}

static intmax_t ldbl_to_imax(long double r)
{
	if (isnan(r)) return 0;
	if (r == -9223372036854775808.0L) return INTMAX_MIN;
	return (intmax_t)r;
}

static uintmax_t ldbl_to_umax(long double r)
{
	if (isnan(r) || r == 0.0L) return 0;
	return (uintmax_t)r;
}

static uint64_t f128_to_mag(f128_u a, int *sign_out, int *valid_out)
{
	if (f128_is_nan(a)) {
		*valid_out = 0;
		return 0;
	}
	*valid_out = 1;
	*sign_out = f128_sign(a);
	if (((a.hi & ~F128_SIGN_BIT) | a.lo) == 0)
		return 0;
	int exp = f128_exp(a) - F128_EXP_BIAS;
	if (exp < 0 || exp > 63) {
		*valid_out = 0;
		return 0;
	}
	uint64_t sig64 = (((a.hi & F128_FRAC_HI) | F128_IMPLICIT) << 15) | (a.lo >> 49);
	return sig64 >> (63 - exp);
}

static intmax_t f128_to_imax(f128_abi_t r)
{
	int sign = 0, valid = 0;
	uint64_t mag = f128_to_mag(f128_from_abi(r), &sign, &valid);
	if (!valid) return 0;
	uint64_t u = sign ? (uint64_t)(0ULL - mag) : mag;
	return (intmax_t)u;
}

static uintmax_t f128_to_umax(f128_abi_t r)
{
	int sign = 0, valid = 0;
	uint64_t mag = f128_to_mag(f128_from_abi(r), &sign, &valid);
	if (!valid) return 0;
	return (uintmax_t)mag;
}

intmax_t __fromfp_int(double x, int round, unsigned int width)
{
	return f64_to_imax(fromfp(x, round, clamp_int_width(width)));
}

uintmax_t __ufromfp_int(double x, int round, unsigned int width)
{
	return f64_to_umax(ufromfp(x, round, clamp_int_width(width)));
}

intmax_t __fromfpx_int(double x, int round, unsigned int width)
{
	return f64_to_imax(fromfpx(x, round, clamp_int_width(width)));
}

uintmax_t __ufromfpx_int(double x, int round, unsigned int width)
{
	return f64_to_umax(ufromfpx(x, round, clamp_int_width(width)));
}

intmax_t __fromfpf_int(float x, int round, unsigned int width)
{
	return f32_to_imax(fromfpf(x, round, clamp_int_width(width)));
}

uintmax_t __ufromfpf_int(float x, int round, unsigned int width)
{
	return f32_to_umax(ufromfpf(x, round, clamp_int_width(width)));
}

intmax_t __fromfpxf_int(float x, int round, unsigned int width)
{
	return f32_to_imax(fromfpxf(x, round, clamp_int_width(width)));
}

uintmax_t __ufromfpxf_int(float x, int round, unsigned int width)
{
	return f32_to_umax(ufromfpxf(x, round, clamp_int_width(width)));
}

intmax_t __fromfpl_int(long double x, int round, unsigned int width)
{
	return ldbl_to_imax(fromfpl(x, round, clamp_int_width(width)));
}

uintmax_t __ufromfpl_int(long double x, int round, unsigned int width)
{
	return ldbl_to_umax(ufromfpl(x, round, clamp_int_width(width)));
}

intmax_t __fromfpxl_int(long double x, int round, unsigned int width)
{
	return ldbl_to_imax(fromfpxl(x, round, clamp_int_width(width)));
}

uintmax_t __ufromfpxl_int(long double x, int round, unsigned int width)
{
	return ldbl_to_umax(ufromfpxl(x, round, clamp_int_width(width)));
}

f128_abi_t fromfpf128(f128_abi_t, int, unsigned int);
f128_abi_t ufromfpf128(f128_abi_t, int, unsigned int);
f128_abi_t fromfpxf128(f128_abi_t, int, unsigned int);
f128_abi_t ufromfpxf128(f128_abi_t, int, unsigned int);

intmax_t __fromfpf128_int(f128_abi_t x, int round, unsigned int width)
{
	return f128_to_imax(fromfpf128(x, round, clamp_int_width(width)));
}

uintmax_t __ufromfpf128_int(f128_abi_t x, int round, unsigned int width)
{
	return f128_to_umax(ufromfpf128(x, round, clamp_int_width(width)));
}

intmax_t __fromfpxf128_int(f128_abi_t x, int round, unsigned int width)
{
	return f128_to_imax(fromfpxf128(x, round, clamp_int_width(width)));
}

uintmax_t __ufromfpxf128_int(f128_abi_t x, int round, unsigned int width)
{
	return f128_to_umax(ufromfpxf128(x, round, clamp_int_width(width)));
}
