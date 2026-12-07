#include "f128_soft.h"

/*
 * Error and gamma functions (erf, erfc, lgamma, tgamma) for IEEE-754 binary128.
 *
 * erf/erfc:
 *   - |x| <= 3.5 : Kummer/Maclaurin series erf(x) = (2/sqrt(pi))*x*e^{-x^2} *
 *                  sum_{k>=0} (2*x^2)^k / (2k + 1)!! (strictly positive terms,
 *                  no alternating cancellation).
 *   - |x| >  3.5 : Laplace continued fraction for erfc(|x|) evaluated backward
 *                  from k = 96.
 *
 * lgamma/tgamma:
 *   - x > 0 : Shift z = x + m until z >= 16 via Gamma(x) = Gamma(z)/prod(x+j),
 *             then evaluate 20-term Bernoulli/Stirling asymptotic series in
 *             double-quad precision.
 *   - x < 0 : Euler reflection Gamma(x) = pi / (sin(pi*x) * Gamma(1 - x)),
 *             computing sin(pi*x) via exact distance d = |x| - round(|x|).
 */

/* 0.5 * ln(2 * pi) in double-quad precision */
static const f128_u c_hl2pi_hi = F128_C(0x3ffed67f1c864bebULL, 0x4a69297920028832ULL);
static const f128_u c_hl2pi_lo = F128_C(0x3f8c011e7d847c68ULL, 0x9a2c5a6ef635189aULL);

/* Stirling coefficients B_{2k} / (2k * (2k - 1)), k = 1..20 */
static const f128_u stirling_c[20] = {
	F128_C(0x3ffb555555555555ULL, 0x5555555555555555ULL),
	F128_C(0xbff66c16c16c16c1ULL, 0x6c16c16c16c16c17ULL),
	F128_C(0x3ff4a01a01a01a01ULL, 0xa01a01a01a01a01aULL),
	F128_C(0xbff4381381381381ULL, 0x3813813813813814ULL),
	F128_C(0x3ff4b951e2b18ff2ULL, 0x3570ea73806e5479ULL),
	F128_C(0xbff5f6ab0d9993c7ULL, 0xc81f6ab0d9993c7dULL),
	F128_C(0x3ff7a41a41a41a41ULL, 0xa41a41a41a41a41aULL),
	F128_C(0xbff9e4286cb0f539ULL, 0x7dc2064a8ed3175cULL),
	F128_C(0x3ffc6fe96381e067ULL, 0xffa1876fe96381e0ULL),
	F128_C(0xbfff6476701181f3ULL, 0x9edbdb9ce625987dULL),
	F128_C(0x4002ace44322ce00ULL, 0x5a74f53910c8b380ULL),
	F128_C(0xc00639b2525cccc1ULL, 0xaab67ee25d73c0f9ULL),
	F128_C(0x400a12234e81b4e8ULL, 0x1b4e81b4e81b4e82ULL),
	F128_C(0xc00e1a198ae1c4abULL, 0x7eb3feddd8496920ULL),
	F128_C(0x401251a2089a6e11ULL, 0xa38433dc9fb888d4ULL),
	F128_C(0xc016d1089b142d35ULL, 0x77880c2d3577880cULL),
	F128_C(0x401b6d29a0f6433bULL, 0x79890cede62433b8ULL),
	F128_C(0xc020445119d9e466ULL, 0xed5d4c049ab892ecULL),
	F128_C(0x402543779bc9d402ULL, 0x4e6a171024e6a171ULL),
	F128_C(0xc02a6800b7bc07a8ULL, 0xc854486b02e295edULL),
};

#define F128_EXP_MAX_ARG 11357
#define F128_EXP_MIN_ARG (-11435)

static dd128_u erf_maclaurin_dd(f128_u ax)
{
	dd128_u x = dd128_from_q(ax);
	dd128_u x2 = __f128_dd_mul(x, x);
	dd128_u two_x2 = __f128_dd_mul_q(x2, f128_two(0));
	dd128_u sum = dd128_from_q(f128_one(0));
	dd128_u term = sum;
	f128_u eps = __f128_ldexp(f128_one(0), -130);
	f128_u ex2;
	int k;

	for (k = 1; k <= 75; k++) {
		dd128_u den = dd128_from_q(__f128_from_i64(2 * k + 1));
		term = __f128_dd_div(__f128_dd_mul(term, two_x2), den);
		sum = __f128_dd_add(sum, term);
		if (__f128_lt(term.hi, eps))
			break;
	}
	ex2 = __f128_exp_dd(dd128_neg(x2));
	sum = __f128_dd_mul(sum, x);
	sum = __f128_dd_mul(sum, (dd128_u){ F128_TWO_SQRT_PI_HI, F128_TWO_SQRT_PI_LO });
	return __f128_dd_mul_q(sum, ex2);
}

static dd128_u erfc_cf_dd(f128_u ax)
{
	dd128_u x = dd128_from_q(ax);
	dd128_u x2 = __f128_dd_mul(x, x);
	dd128_u v = x;
	f128_u ex2;
	int k;

	for (k = 96; k >= 1; k--) {
		dd128_u ak = dd128_from_q(__f128_ldexp(__f128_from_i64(k), -1));
		v = __f128_dd_add(x, __f128_dd_div(ak, v));
	}
	ex2 = __f128_exp_dd(dd128_neg(x2));
	return __f128_dd_div(dd128_from_q(ex2),
		__f128_dd_mul((dd128_u){ F128_SQRT_PI_HI, F128_SQRT_PI_LO }, v));
}

static f128_u __f128_erf(f128_u x)
{
	int sx;
	f128_u ax, r, thresh;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_zero(x))
		return x;
	sx = f128_sign(x);
	if (f128_is_inf(x))
		return f128_one(sx);
	ax = f128_abs(x);
	if (__f128_lt(ax, __f128_ldexp(f128_one(0), -60))) {
		r = __f128_mul(ax, F128_TWO_SQRT_PI_HI);
		return sx ? f128_neg(r) : r;
	}
	thresh = __f128_ldexp(__f128_from_i64(7), -1); /* 3.5 */
	if (__f128_le(ax, thresh)) {
		r = dd128_sum(erf_maclaurin_dd(ax));
	} else if (__f128_gt(ax, __f128_from_i64(107))) {
		r = f128_one(0);
	} else {
		dd128_u c = erfc_cf_dd(ax);
		r = dd128_sum(__f128_dd_sub(dd128_from_q(f128_one(0)), c));
	}
	return sx ? f128_neg(r) : r;
}

static f128_u __f128_erfc(f128_u x)
{
	int sx;
	f128_u ax, thresh, r;
	dd128_u e, c;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	sx = f128_sign(x);
	if (f128_is_zero(x))
		return f128_one(0);
	if (f128_is_inf(x))
		return sx ? f128_two(0) : f128_zero(0);

	ax = f128_abs(x);
	thresh = __f128_ldexp(__f128_from_i64(7), -1); /* 3.5 */
	if (__f128_le(ax, thresh)) {
		e = erf_maclaurin_dd(ax);
		c = sx ? __f128_dd_add_q(e, f128_one(0))
			: __f128_dd_sub(dd128_from_q(f128_one(0)), e);
		return dd128_sum(c);
	}
	/* erfc(x) underflows binary128 subnormals past x ~= 106.5 */
	if (__f128_gt(ax, __f128_from_i64(107)))
		return sx ? f128_two(0) : __f128_underflow(f128_zero(0));

	c = erfc_cf_dd(ax);
	if (sx)
		return dd128_sum(__f128_dd_sub(dd128_from_q(f128_two(0)), c));
	r = dd128_sum(c);
	if (f128_is_zero(r))
		return __f128_underflow(f128_zero(0));
	return r;
}

static dd128_u lgamma_pos_dd(dd128_u z)
{
	dd128_u prod = dd128_from_q(f128_one(0));
	f128_u sixteen = __f128_from_i64(16);
	dd128_u lnz, zhalf, s, invz, invz2, p, lg;
	int k;

	while (__f128_lt(z.hi, sixteen)) {
		prod = __f128_dd_mul(prod, z);
		z = __f128_dd_add_q(z, f128_one(0));
	}

	lnz = __f128_dd_log(z);
	zhalf = __f128_dd_sub(z, dd128_from_q(f128_half(0)));
	invz = __f128_dd_div(dd128_from_q(f128_one(0)), z);
	invz2 = __f128_dd_mul(invz, invz);

	s = (dd128_u){ f128_zero(0), f128_zero(0) };
	for (k = 19; k >= 0; k--)
		s = __f128_dd_add(dd128_from_q(stirling_c[k]), __f128_dd_mul(s, invz2));
	p = __f128_dd_mul(s, invz);

	lg = __f128_dd_sub(__f128_dd_mul(zhalf, lnz), z);
	lg = __f128_dd_add(lg, (dd128_u){ c_hl2pi_hi, c_hl2pi_lo });
	lg = __f128_dd_add(lg, p);
	if (!f128_is_pos_one(prod.hi) || !f128_is_zero(prod.lo))
		lg = __f128_dd_sub(lg, __f128_dd_log(prod));
	return lg;
}

static int neg_gamma_refl(f128_u x, dd128_u *lg_mag, int *sg_out)
{
	f128_u ax = f128_abs(x);
	f128_u n = __f128_round(ax);
	f128_u fl = __f128_floor(ax);
	f128_u ad = f128_abs(__f128_sub(ax, n));
	f128_u quarter = __f128_ldexp(f128_one(0), -2);
	dd128_u pi_dd = { F128_PI_HI, F128_PI_LO };
	dd128_u sinpix, ln_rat, one_minus_x;

	*sg_out = __f128_is_odd_int(fl) ? 1 : -1;
	/* Keep kernel argument <= pi/4: for |d| in (0.25, 0.5], sin(pi*|d|) = cos(pi*(0.5 - |d|)) */
	if (__f128_gt(ad, quarter)) {
		f128_u u = __f128_sub(f128_half(0), ad);
		sinpix = __f128_cos_kernel_dd(__f128_dd_mul_q(pi_dd, u));
	} else {
		sinpix = __f128_sin_kernel_dd(__f128_dd_mul_q(pi_dd, ad));
	}
	if (f128_is_zero(sinpix.hi))
		return -1;

	ln_rat = __f128_dd_sub(__f128_dd_log(pi_dd), __f128_dd_log(sinpix));
	one_minus_x = __f128_dd_add_q(dd128_from_q(ax), f128_one(0));
	*lg_mag = __f128_dd_sub(ln_rat, lgamma_pos_dd(one_minus_x));
	return 0;
}

static f128_u __f128_lgamma(f128_u x)
{
	dd128_u lg;
	int sg = 1;
	f128_u r;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_inf(x))
		return f128_inf(0);
	if (f128_is_zero(x)) {
		__signgam = f128_sign(x) ? -1 : 1;
		return __f128_pole(0);
	}
	if (__f128_eq(x, f128_one(0)) || __f128_eq(x, f128_two(0))) {
		__signgam = 1;
		return f128_zero(0);
	}
	if (__f128_lt(f128_abs(x), __f128_ldexp(f128_one(0), -116))) {
		__signgam = f128_sign(x) ? -1 : 1;
		return f128_neg(__f128_log(f128_abs(x)));
	}
	if (f128_sign(x)) {
		if (__f128_is_int(x) || neg_gamma_refl(x, &lg, &sg) < 0)
			return __f128_pole(0);
		__signgam = sg;
		return dd128_sum(lg);
	}
	__signgam = 1;
	r = dd128_sum(lgamma_pos_dd(dd128_from_q(x)));
	if (f128_is_inf(r))
		errno = ERANGE;
	return r;
}

static f128_u __f128_tgamma(f128_u x)
{
	dd128_u lg;
	int sg = 1;
	f128_u r;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_zero(x))
		return __f128_pole(f128_sign(x));
	if (f128_is_inf(x))
		return f128_sign(x) ? __f128_domain(x) : x;
	if (f128_sign(x)) {
		if (__f128_is_int(x))
			return __f128_domain(x);
		if (__f128_lt(x, __f128_from_i64(-1760))) {
			f128_u fl = __f128_floor(f128_abs(x));
			return __f128_underflow(f128_zero(__f128_is_odd_int(fl) ? 0 : 1));
		}
		if (neg_gamma_refl(x, &lg, &sg) < 0)
			return __f128_domain(x);
		if (__f128_gt(lg.hi, __f128_from_i64(F128_EXP_MAX_ARG)))
			return __f128_overflow(sg < 0);
		if (__f128_lt(lg.hi, __f128_from_i64(F128_EXP_MIN_ARG)))
			return __f128_underflow(f128_zero(sg < 0));
		r = __f128_exp_dd(lg);
		if (f128_is_inf(r))
			errno = ERANGE;
		return sg < 0 ? f128_neg(r) : r;
	}
	/* Exact factorial fast path for small positive integers 1! .. 20! */
	if (__f128_is_int(x) && __f128_le(x, __f128_from_i64(21))) {
		int n = (int)__f128_to_double(x), i;
		f128_u p = f128_one(0);
		for (i = 2; i < n; i++)
			p = __f128_mul(p, __f128_from_i64(i));
		return p;
	}
	/* 1755.55! overflows binary128 max (~1.1897e4932) */
	if (__f128_gt(x, __f128_from_i64(1756)))
		return __f128_overflow(0);
	lg = lgamma_pos_dd(dd128_from_q(x));
	if (__f128_gt(lg.hi, __f128_from_i64(F128_EXP_MAX_ARG)))
		return __f128_overflow(0);
	r = __f128_exp_dd(lg);
	if (f128_is_inf(r))
		errno = ERANGE;
	return r;
}

f128_abi_t erff128(f128_abi_t x) { return f128_to_abi(__f128_erf(f128_from_abi(x))); }
f128_abi_t erfcf128(f128_abi_t x) { return f128_to_abi(__f128_erfc(f128_from_abi(x))); }
f128_abi_t lgammaf128(f128_abi_t x) { return f128_to_abi(__f128_lgamma(f128_from_abi(x))); }
f128_abi_t tgammaf128(f128_abi_t x) { return f128_to_abi(__f128_tgamma(f128_from_abi(x))); }
