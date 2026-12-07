#include "f128_soft.h"

/*
 * Hyperbolic and inverse hyperbolic functions for IEEE-754 binary128.
 *
 * For large |x| (> 120), sinh/cosh evaluate exp(|x| - ln 2) directly so inputs
 * in (11356.52, 11357.21) where exp(|x|) overflows binary128 but exp(|x|)/2 is
 * still finite do not overflow prematurely.
 */

#define F128_HYP_MAX_ARG 11358

static f128_u exp_half_large(f128_u ax)
{
	dd128_u shifted = __f128_dd_sub(dd128_from_q(ax),
		(dd128_u){ F128_LN2_HI, F128_LN2_LO });
	f128_u r = __f128_exp_dd(shifted);
	if (f128_is_inf(r))
		errno = ERANGE;
	return r;
}

hidden f128_u __f128_sinh(f128_u x)
{
	int sx;
	f128_u ax, em, r;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_zero(x) || f128_is_inf(x))
		return x;

	sx = f128_sign(x);
	ax = f128_abs(x);
	if (__f128_gt(ax, __f128_from_i64(F128_HYP_MAX_ARG)))
		return __f128_overflow(sx);
	if (__f128_gt(ax, __f128_from_i64(120))) {
		r = exp_half_large(ax);
		return sx ? f128_neg(r) : r;
	}
	/* sinh(x) = 0.5 * expm1(x) * (expm1(x) + 2) / (expm1(x) + 1) */
	em = __f128_expm1(ax);
	r = __f128_mul(f128_half(0), __f128_mul(em, __f128_div(__f128_add(em, f128_two(0)),
		__f128_add(em, f128_one(0)))));
	return sx ? f128_neg(r) : r;
}

hidden f128_u __f128_cosh(f128_u x)
{
	f128_u ax = f128_abs(x), e;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_zero(x))
		return f128_one(0);
	if (f128_is_inf(ax))
		return ax;

	if (__f128_gt(ax, __f128_from_i64(F128_HYP_MAX_ARG)))
		return __f128_overflow(0);
	if (__f128_gt(ax, __f128_from_i64(120)))
		return exp_half_large(ax);

	e = __f128_exp(ax);
	return __f128_mul(f128_half(0), __f128_add(e, __f128_div(f128_one(0), e)));
}

static f128_u __f128_tanh(f128_u x)
{
	int sx;
	f128_u ax, em, r;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_zero(x))
		return x;
	sx = f128_sign(x);
	if (f128_is_inf(x))
		return f128_one(sx);
	ax = f128_abs(x);
	/* For |x| > 42, 1 - tanh(|x|) < 2 * exp(-84) < 2^-120 (rounds to +-1) */
	if (__f128_gt(ax, __f128_from_i64(42)))
		return f128_one(sx);
	if (__f128_lt(ax, __f128_ldexp(f128_one(0), -58)))
		return x;
	em = __f128_expm1(__f128_ldexp(ax, 1));
	r = __f128_div(em, __f128_add(em, f128_two(0)));
	return sx ? f128_neg(r) : r;
}

static f128_u __f128_asinh(f128_u x)
{
	int sx;
	f128_u ax, r;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_inf(x) || f128_is_zero(x))
		return x;
	sx = f128_sign(x);
	ax = f128_abs(x);
	if (__f128_gt(ax, __f128_ldexp(f128_one(0), 60))) {
		r = dd128_sum(__f128_dd_add(__f128_log_dd(ax),
			(dd128_u){ F128_LN2_HI, F128_LN2_LO }));
	} else if (__f128_lt(ax, __f128_ldexp(f128_one(0), -58))) {
		return x;
	} else {
		f128_u x2 = __f128_mul(ax, ax);
		f128_u den = __f128_add(f128_one(0), __f128_sqrt(__f128_add(f128_one(0), x2)));
		r = __f128_log1p(__f128_add(ax, __f128_div(x2, den)));
	}
	return sx ? f128_neg(r) : r;
}

static f128_u __f128_acosh(f128_u x)
{
	f128_u one = f128_one(0), dm1;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (__f128_lt(x, one))
		return __f128_domain(x);
	if (f128_is_inf(x))
		return x;
	if (__f128_eq(x, one))
		return f128_zero(0);
	if (__f128_gt(x, __f128_ldexp(one, 60)))
		return dd128_sum(__f128_dd_add(__f128_log_dd(x),
			(dd128_u){ F128_LN2_HI, F128_LN2_LO }));
	dm1 = __f128_sub(x, one);
	return __f128_log1p(__f128_add(dm1,
		__f128_sqrt(__f128_mul(dm1, __f128_add(x, one)))));
}

static f128_u __f128_atanh(f128_u x)
{
	int sx;
	f128_u ax, one = f128_one(0), r;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_zero(x))
		return x;
	sx = f128_sign(x);
	ax = f128_abs(x);
	if (__f128_gt(ax, one))
		return __f128_domain(x);
	if (__f128_eq(ax, one))
		return __f128_pole(sx);
	if (__f128_lt(ax, __f128_ldexp(one, -58)))
		return x;
	r = __f128_mul(f128_half(0),
		__f128_log1p(__f128_div(__f128_ldexp(ax, 1), __f128_sub(one, ax))));
	return sx ? f128_neg(r) : r;
}

f128_abi_t sinhf128(f128_abi_t x) { return f128_to_abi(__f128_sinh(f128_from_abi(x))); }
f128_abi_t coshf128(f128_abi_t x) { return f128_to_abi(__f128_cosh(f128_from_abi(x))); }
f128_abi_t tanhf128(f128_abi_t x) { return f128_to_abi(__f128_tanh(f128_from_abi(x))); }
f128_abi_t asinhf128(f128_abi_t x) { return f128_to_abi(__f128_asinh(f128_from_abi(x))); }
f128_abi_t acoshf128(f128_abi_t x) { return f128_to_abi(__f128_acosh(f128_from_abi(x))); }
f128_abi_t atanhf128(f128_abi_t x) { return f128_to_abi(__f128_atanh(f128_from_abi(x))); }
