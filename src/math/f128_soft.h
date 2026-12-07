#ifndef F128_SOFT_H
#define F128_SOFT_H

#include <errno.h>
#include <fenv.h>
#include <float.h>
#include <stdint.h>
#include <string.h>
#include "features.h"
#include "libm.h"

/*
 * Portable IEEE-754 binary128 (_Float128) software arithmetic and ABI layer.
 *
 * On x86_64 and i386, _Float128 is passed in SSE/memory via compiler __float128
 * while long double is 80-bit x87 extended precision. On AArch64 and RISC-V64,
 * long double is already IEEE-754 binary128 (LDBL_MANT_DIG == 113).
 *
 * Unpacked word representation in f128_u { lo, hi }:
 *   hi[63]    : 1-bit sign (0 = positive, 1 = negative)
 *   hi[62:48] : 15-bit biased exponent (bias 16383 = 0x3fff;
 *               0 = zero/subnormal, 0x7fff = infinity/NaN)
 *   hi[47:0]  : upper 48 explicit fraction bits (implicit 1 at hi[48])
 *   lo[63:0]  : lower 64 explicit fraction bits (112 total fraction bits,
 *               113-bit significand precision)
 */

#if defined(__clang__) && defined(__is_identifier)
# if !__is_identifier(_Float128)
#  define F128_HAS_BUILTIN_KEYWORD 1
# endif
#elif defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 7 && defined(__FLT128_MANT_DIG__)
# define F128_HAS_BUILTIN_KEYWORD 1
#endif

#if defined(F128_HAS_BUILTIN_KEYWORD)
__extension__ typedef _Float128 f128_abi_t;
#elif defined(__FLOAT128__) || defined(__SIZEOF_FLOAT128__)
__extension__ typedef __float128 f128_abi_t;
#else
typedef long double f128_abi_t;
#endif

#if defined(__GNUC__) || defined(__clang__)
__extension__ typedef _Complex float __attribute__((mode(TC))) cf128_abi_t;
#else
typedef _Complex long double cf128_abi_t;
#endif

typedef struct {
	uint64_t lo;
	uint64_t hi;
} f128_u;

/* Double-quad (unevaluated sum hi + lo, ~226 bits of precision) */
typedef struct {
	f128_u hi;
	f128_u lo;
} dd128_u;

#define F128_C(h, l) ((f128_u){ (l), (h) })

/* IEEE-754 binary128 bit-layout constants */
#define F128_MANT_BITS       112
#define F128_PREC_BITS       113
#define F128_HI_FRAC_BITS    48
#define F128_EXP_BITS        15
#define F128_EXP_BIAS        0x3fff
#define F128_EXP_INF_NAN     0x7fff
#define F128_MAX_EXP         16383
#define F128_MIN_NORMAL_EXP  (-16382)

#define F128_SIGN_BIT        (UINT64_C(1) << 63)
#define F128_EXP_MASK        UINT64_C(0x7fff)
#define F128_FRAC_HI         ((UINT64_C(1) << F128_HI_FRAC_BITS) - 1)
#define F128_IMPLICIT        (UINT64_C(1) << F128_HI_FRAC_BITS)
#define F128_CARRY_BIT       (UINT64_C(1) << (F128_HI_FRAC_BITS + 1))
#define F128_QNAN_BIT        (UINT64_C(1) << (F128_HI_FRAC_BITS - 1))

#define F128_ONE_HI          ((uint64_t)F128_EXP_BIAS << F128_HI_FRAC_BITS)
#define F128_INF_HI          (F128_EXP_MASK << F128_HI_FRAC_BITS)
#define F128_NAN_HI          (F128_INF_HI | F128_QNAN_BIT)
#define F128_MAX_HI          (((F128_EXP_MASK - 1) << F128_HI_FRAC_BITS) | F128_FRAC_HI)

/* C23 integer-rounding direction codes (matching <math.h> FP_INT_*) */
#ifndef FP_INT_UPWARD
#define FP_INT_UPWARD            0
#define FP_INT_DOWNWARD          1
#define FP_INT_TOWARDZERO        2
#define FP_INT_TONEARESTFROMZERO 3
#define FP_INT_TONEAREST         4
#endif

static inline f128_u f128_from_abi(f128_abi_t f)
{
	uint64_t w[2];
	memcpy(w, &f, sizeof w);
#if __BYTE_ORDER == __LITTLE_ENDIAN
	return (f128_u){ w[0], w[1] };
#else
	return (f128_u){ w[1], w[0] };
#endif
}

static inline f128_abi_t f128_to_abi(f128_u u)
{
	uint64_t w[2];
	f128_abi_t f;
#if __BYTE_ORDER == __LITTLE_ENDIAN
	w[0] = u.lo;
	w[1] = u.hi;
#else
	w[0] = u.hi;
	w[1] = u.lo;
#endif
	memcpy(&f, w, sizeof f);
	return f;
}

static inline void cf128_from_abi(cf128_abi_t c, f128_u *re, f128_u *im)
{
	f128_abi_t parts[2];
	memcpy(parts, &c, sizeof parts);
	*re = f128_from_abi(parts[0]);
	*im = f128_from_abi(parts[1]);
}

static inline cf128_abi_t cf128_to_abi(f128_u re, f128_u im)
{
	f128_abi_t parts[2];
	cf128_abi_t c;
	parts[0] = f128_to_abi(re);
	parts[1] = f128_to_abi(im);
	memcpy(&c, parts, sizeof c);
	return c;
}

static inline int f128_sign(f128_u a)
{
	return (int)(a.hi >> 63);
}

static inline int f128_exp(f128_u a)
{
	return (int)((a.hi >> F128_HI_FRAC_BITS) & F128_EXP_MASK);
}

static inline int f128_is_nan(f128_u a)
{
	return f128_exp(a) == F128_EXP_INF_NAN && (((a.hi & F128_FRAC_HI) | a.lo) != 0);
}

static inline int f128_is_snan(f128_u a)
{
	return f128_is_nan(a) && !(a.hi & F128_QNAN_BIT);
}

static inline int f128_is_inf(f128_u a)
{
	return (a.hi & ~F128_SIGN_BIT) == F128_INF_HI && a.lo == 0;
}

static inline int f128_is_zero(f128_u a)
{
	return ((a.hi & ~F128_SIGN_BIT) | a.lo) == 0;
}

static inline int f128_is_finite(f128_u a)
{
	return f128_exp(a) != F128_EXP_INF_NAN;
}

static inline int f128_is_pos_one(f128_u a)
{
	return a.hi == F128_ONE_HI && a.lo == 0;
}

static inline f128_u f128_pack_raw(int sign, int exp, uint64_t frac_hi, uint64_t lo)
{
	return (f128_u){
		lo,
		(sign ? F128_SIGN_BIT : 0) | ((uint64_t)exp << F128_HI_FRAC_BITS) | (frac_hi & F128_FRAC_HI)
	};
}

static inline f128_u f128_zero(int sign)
{
	return (f128_u){ 0, sign ? F128_SIGN_BIT : 0 };
}

static inline f128_u f128_inf(int sign)
{
	return (f128_u){ 0, (sign ? F128_SIGN_BIT : 0) | F128_INF_HI };
}

static inline f128_u f128_nan(int sign)
{
	return (f128_u){ 0, (sign ? F128_SIGN_BIT : 0) | F128_NAN_HI };
}

static inline f128_u f128_quiet_nan(f128_u a)
{
	return (f128_u){ a.lo, a.hi | F128_QNAN_BIT };
}

static inline f128_u f128_canon_nan(f128_u a)
{
	if (f128_is_snan(a))
		feraiseexcept(FE_INVALID);
	return f128_quiet_nan(a);
}

static inline f128_u f128_abs(f128_u a)
{
	return (f128_u){ a.lo, a.hi & ~F128_SIGN_BIT };
}

static inline f128_u f128_neg(f128_u a)
{
	return (f128_u){ a.lo, a.hi ^ F128_SIGN_BIT };
}

static inline f128_u f128_copysign(f128_u x, f128_u y)
{
	return (f128_u){ x.lo, (x.hi & ~F128_SIGN_BIT) | (y.hi & F128_SIGN_BIT) };
}

static inline f128_u f128_one(int sign)
{
	return f128_pack_raw(sign, F128_EXP_BIAS, 0, 0);
}

static inline f128_u f128_half(int sign)
{
	return f128_pack_raw(sign, F128_EXP_BIAS - 1, 0, 0);
}

static inline f128_u f128_two(int sign)
{
	return f128_pack_raw(sign, F128_EXP_BIAS + 1, 0, 0);
}

static inline dd128_u dd128_from_q(f128_u hi)
{
	return (dd128_u){ hi, f128_zero(0) };
}

static inline dd128_u dd128_neg(dd128_u a)
{
	return (dd128_u){ f128_neg(a.hi), f128_neg(a.lo) };
}

hidden f128_u __f128_domain(f128_u a);
hidden f128_u __f128_pole(int sign);
hidden f128_u __f128_overflow(int sign);
hidden f128_u __f128_underflow(f128_u x);

hidden f128_u __f128_add(f128_u a, f128_u b);
hidden f128_u __f128_sub(f128_u a, f128_u b);
hidden f128_u __f128_mul(f128_u a, f128_u b);
hidden f128_u __f128_div(f128_u a, f128_u b);
hidden f128_u __f128_fma(f128_u a, f128_u b, f128_u c);
hidden f128_u __f128_sqrt(f128_u a);
hidden int __f128_eq(f128_u a, f128_u b);
hidden int __f128_lt(f128_u a, f128_u b);
hidden int __f128_le(f128_u a, f128_u b);
hidden int __f128_gt(f128_u a, f128_u b);
hidden int __f128_ge(f128_u a, f128_u b);

static inline f128_u dd128_sum(dd128_u a)
{
	return __f128_add(a.hi, a.lo);
}

hidden f128_u __f128_from_i64(int64_t v);
hidden f128_u __f128_from_u64(uint64_t v);
hidden f128_u __f128_from_double(double d);
hidden double __f128_to_double(f128_u a);
hidden f128_u __f128_from_ld80(long double ld);
hidden long double __f128_to_ld80(f128_u a);

hidden f128_u __f128_round_int(f128_u a, int round_dir, int *inexact_out);
hidden f128_u __f128_trunc(f128_u a);
hidden f128_u __f128_floor(f128_u a);
hidden f128_u __f128_ceil(f128_u a);
hidden f128_u __f128_round(f128_u a);
hidden f128_u __f128_roundeven(f128_u a);
hidden f128_u __f128_frexp(f128_u a, int *eptr);
hidden f128_u __f128_ldexp(f128_u a, int n);
hidden f128_u __f128_modf(f128_u a, f128_u *iptr);
hidden f128_u __f128_fmod(f128_u a, f128_u b);
hidden int __f128_is_odd_int(f128_u a);
hidden int __f128_is_int(f128_u a);

hidden dd128_u __f128_dd_add(dd128_u a, dd128_u b);
hidden dd128_u __f128_dd_sub(dd128_u a, dd128_u b);
hidden dd128_u __f128_dd_mul(dd128_u a, dd128_u b);
hidden dd128_u __f128_dd_div(dd128_u a, dd128_u b);
hidden dd128_u __f128_dd_add_q(dd128_u a, f128_u b);
hidden dd128_u __f128_dd_mul_q(dd128_u a, f128_u b);

hidden int __f128_rem_pio2(f128_u a, f128_u *rhi, f128_u *rlo);

hidden f128_u __f128_exp(f128_u a);
hidden f128_u __f128_exp_dd(dd128_u x);
hidden f128_u __f128_expm1(f128_u a);
hidden dd128_u __f128_log_dd(f128_u a);
hidden dd128_u __f128_dd_log(dd128_u z);
hidden f128_u __f128_log(f128_u a);
hidden f128_u __f128_log1p(f128_u a);
hidden f128_u __f128_hypot(f128_u x, f128_u y);

hidden f128_u __f128_sin(f128_u x);
hidden void __f128_sincos(f128_u x, f128_u *s, f128_u *c);
hidden dd128_u __f128_sin_kernel_dd(dd128_u r);
hidden dd128_u __f128_cos_kernel_dd(dd128_u r);
hidden f128_u __f128_tan(f128_u x);
hidden f128_u __f128_atan2(f128_u y, f128_u x);

/* Rotate kernel (sin(r), cos(r)) by n * (pi/2) according to quadrant n mod 4 */
static inline void f128_sincos_quadrant(int n, dd128_u sk, dd128_u ck,
	dd128_u *s_out, dd128_u *c_out)
{
	switch (n & 3) {
	case 0:
		*s_out = sk;
		*c_out = ck;
		break;
	case 1:
		*s_out = ck;
		*c_out = dd128_neg(sk);
		break;
	case 2:
		*s_out = dd128_neg(sk);
		*c_out = dd128_neg(ck);
		break;
	default:
		*s_out = dd128_neg(ck);
		*c_out = sk;
		break;
	}
}

hidden f128_u __f128_sinh(f128_u x);
hidden f128_u __f128_cosh(f128_u x);

hidden f128_u __f128_j0(f128_u x);
hidden f128_u __f128_j1(f128_u x);
hidden f128_u __f128_jn(int n, f128_u x);
hidden f128_u __f128_y0(f128_u x);
hidden f128_u __f128_y1(f128_u x);
hidden f128_u __f128_yn(int n, f128_u x);

/* Double-quad mathematical constants (~226-bit precision) */
#define F128_PI_HI          F128_C(0x4000921fb54442d1ULL, 0x8469898cc51701b8ULL)
#define F128_PI_LO          F128_C(0x3f8dcd129024e088ULL, 0xa67cc74020bbea64ULL)
#define F128_PI_2_HI        F128_C(0x3fff921fb54442d1ULL, 0x8469898cc51701b8ULL)
#define F128_PI_2_LO        F128_C(0x3f8ccd129024e088ULL, 0xa67cc74020bbea64ULL)
#define F128_PI_4_HI        F128_C(0x3ffe921fb54442d1ULL, 0x8469898cc51701b8ULL)
#define F128_PI_4_LO        F128_C(0x3f8bcd129024e088ULL, 0xa67cc74020bbea64ULL)
#define F128_LN2_HI         F128_C(0x3ffe62e42fefa39eULL, 0xf35793c7673007e6ULL)
#define F128_LN2_LO         F128_C(0xbf8a2a17e1979b31ULL, 0xace93a4ebe5d148fULL)
#define F128_LN10_HI        F128_C(0x400026bb1bbb5551ULL, 0x582dd4adac5705a6ULL)
#define F128_LN10_LO        F128_C(0x3f8c451c51fd9f3bULL, 0x4bbf21d078c3d040ULL)
#define F128_INV_LN2_HI     F128_C(0x3fff71547652b82fULL, 0xe1777d0ffda0d23aULL)
#define F128_INV_LN2_LO     F128_C(0x3f8df4475abbd546ULL, 0xeb4ad2c45928b367ULL)
#define F128_INV_LN10_HI    F128_C(0x3ffdbcb7b1526e50ULL, 0xe32a6ab7555f5a68ULL)
#define F128_INV_LN10_LO    F128_C(0xbf8b1e6e08e5cfedULL, 0xd1b2efee2e0695d8ULL)
#define F128_SQRT_PI_HI     F128_C(0x3fffc5bf891b4ef6ULL, 0xaa79c3b0520d5db9ULL)
#define F128_SQRT_PI_LO     F128_C(0x3f8cc1ff1c90aa37ULL, 0xb1d9296e50805e9fULL)
#define F128_TWO_SQRT_PI_HI F128_C(0x3fff20dd750429b6ULL, 0xd11ae3a914fed7feULL)
#define F128_TWO_SQRT_PI_LO F128_C(0xbf8de5df5fb2f8a2ULL, 0x9e0c574632f53e7aULL)
#define F128_INV_PI_HI      F128_C(0x3ffd45f306dc9c88ULL, 0x2a53f84eafa3ea6aULL)
#define F128_INV_PI_LO      F128_C(0xbf8b11f924eb5336ULL, 0x1de37df00d74e2a1ULL)
#define F128_EULER_HI       F128_C(0x3ffe2788cfc6fb61ULL, 0x8f49a37c7f0202a6ULL)
#define F128_EULER_LO       F128_C(0xbf8ca54af1899e28ULL, 0x4d19ff379fe10661ULL)
#define F128_LOG10_2_HI     F128_C(0x3ffd34413509f79fULL, 0xef311f12b35816f9ULL)
#define F128_LOG10_2_LO     F128_C(0x3f8a17826ad30c54ULL, 0x3d1f3498a5e6f26bULL)
#define F128_PIO2_1         F128_C(0x3fff921fb54442d1ULL, 0x8469898cc51701b8ULL)
#define F128_PIO2_2         F128_C(0x3f8ccd129024e088ULL, 0xa67cc74020bbea64ULL)
#define F128_PIO2_3         F128_C(0xbf1a3b19376bad7dULL, 0xe19c72fec8841abaULL)

#endif
