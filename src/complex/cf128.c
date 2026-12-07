#include "../math/f128_soft.h"

f128_abi_t cabsf128(cf128_abi_t z)
{
	f128_u re, im;
	cf128_from_abi(z, &re, &im);
	return f128_to_abi(__f128_hypot(re, im));
}

cf128_abi_t csqrtf128(cf128_abi_t z)
{
	f128_u x, y, re, im, ax, ay, r, t;
	int32_t scale = 0, ex, ey, mx;

	cf128_from_abi(z, &x, &y);

	if (f128_is_inf(y)) {
		return cf128_to_abi(f128_inf(0), y);
	}
	if (f128_is_nan(x)) {
		f128_u q = f128_canon_nan(x);
		if (f128_is_snan(y))
			feraiseexcept(FE_INVALID);
		return cf128_to_abi(q, q);
	}
	if (f128_is_inf(x)) {
		if (f128_is_nan(y)) {
			f128_u q = f128_canon_nan(y);
			if (f128_sign(x))
				return cf128_to_abi(q, f128_inf(0));
			return cf128_to_abi(f128_inf(0), q);
		}
		if (f128_sign(x))
			return cf128_to_abi(f128_zero(0), f128_copysign(f128_inf(0), y));
		return cf128_to_abi(f128_inf(0), f128_copysign(f128_zero(0), y));
	}
	if (f128_is_nan(y)) {
		f128_u q = f128_canon_nan(y);
		return cf128_to_abi(q, q);
	}
	if (f128_is_zero(x) && f128_is_zero(y)) {
		return cf128_to_abi(f128_zero(0), y);
	}

	ax = f128_abs(x);
	ay = f128_abs(y);
	ex = f128_is_zero(ax) ? -20000 : f128_exp(ax) - F128_EXP_BIAS;
	ey = f128_is_zero(ay) ? -20000 : f128_exp(ay) - F128_EXP_BIAS;
	mx = ex > ey ? ex : ey;
	if (mx > 16300) scale = -8192;
	else if (mx < -16300) scale = 8192;
	if (scale) {
		scale &= ~1;
		ax = __f128_ldexp(ax, scale);
		ay = __f128_ldexp(ay, scale);
	}

	r = __f128_hypot(ax, ay);
	t = __f128_sqrt(__f128_ldexp(__f128_add(ax, r), -1));

	if (!f128_sign(x)) {
		re = t;
		im = __f128_div(ay, __f128_ldexp(t, 1));
	} else {
		re = __f128_div(ay, __f128_ldexp(t, 1));
		im = t;
	}
	if (scale) {
		re = __f128_ldexp(re, -scale / 2);
		im = __f128_ldexp(im, -scale / 2);
	}
	im = f128_copysign(im, y);
	return cf128_to_abi(re, im);
}

static void clog_parts(f128_u x, f128_u y, f128_u *re_out, f128_u *im_out)
{
	int32_t ex, ey, mx, scale = 0;
	f128_u sx, sy, h;

	if (f128_is_zero(x) && f128_is_zero(y)) {
		feraiseexcept(FE_DIVBYZERO);
		*re_out = f128_inf(1);
		*im_out = __f128_atan2(y, x);
		return;
	}
	if (f128_is_inf(x) || f128_is_inf(y)) {
		if (f128_is_snan(x) || f128_is_snan(y))
			feraiseexcept(FE_INVALID);
		*re_out = f128_inf(0);
		*im_out = __f128_atan2(y, x);
		return;
	}
	if (f128_is_nan(x) || f128_is_nan(y)) {
		f128_u q = f128_is_nan(x) ? f128_canon_nan(x) : f128_canon_nan(y);
		if (f128_is_snan(x) || f128_is_snan(y))
			feraiseexcept(FE_INVALID);
		*re_out = q;
		*im_out = q;
		return;
	}

	{
		f128_u ax = f128_abs(x), ay = f128_abs(y), big, small;
		if (__f128_ge(ax, ay)) {
			big = ax;
			small = ay;
		} else {
			big = ay;
			small = ax;
		}
		if (f128_is_zero(small)) {
			*re_out = __f128_log(big);
		} else if (__f128_ge(big, f128_half(0)) &&
		           __f128_le(big, __f128_ldexp(__f128_from_i64(3), -1))) {
			dd128_u bdd = { big, f128_zero(0) };
			dd128_u sdd = { small, f128_zero(0) };
			dd128_u s2 = __f128_dd_mul(sdd, sdd);
			dd128_u t;
			if (__f128_lt(big, __f128_from_double(0.85))) {
				t = __f128_dd_sub(__f128_dd_add(__f128_dd_mul(bdd, bdd), s2),
					(dd128_u){ f128_one(0), f128_zero(0) });
			} else {
				dd128_u bm1 = { __f128_sub(big, f128_one(0)), f128_zero(0) };
				dd128_u bp1 = __f128_dd_add_q(bdd, f128_one(0));
				t = __f128_dd_add(__f128_dd_mul(bm1, bp1), s2);
			}
			*re_out = __f128_ldexp(__f128_log1p(__f128_add(t.hi, t.lo)), -1);
		} else {
			dd128_u lnh_dd;
			ex = f128_is_zero(ax) ? -20000 : f128_exp(ax) - F128_EXP_BIAS;
			ey = f128_is_zero(ay) ? -20000 : f128_exp(ay) - F128_EXP_BIAS;
			mx = ex > ey ? ex : ey;
			if (mx > 16300) scale = -8192;
			else if (mx < -16300) scale = 8192;
			sx = scale ? __f128_ldexp(ax, scale) : ax;
			sy = scale ? __f128_ldexp(ay, scale) : ay;
			h = __f128_hypot(sx, sy);
			lnh_dd = __f128_log_dd(h);
			if (scale) {
				dd128_u sln2 = __f128_dd_mul_q(
					(dd128_u){ F128_LN2_HI, F128_LN2_LO },
					__f128_from_i64(scale));
				lnh_dd = __f128_dd_sub(lnh_dd, sln2);
			}
			*re_out = __f128_add(lnh_dd.hi, lnh_dd.lo);
		}
	}
	*im_out = __f128_atan2(y, x);
}

cf128_abi_t clogf128(cf128_abi_t z)
{
	f128_u x, y, re, im;
	cf128_from_abi(z, &x, &y);
	clog_parts(x, y, &re, &im);
	return cf128_to_abi(re, im);
}

static void cexp_parts(f128_u x, f128_u y, f128_u *re_out, f128_u *im_out)
{
	f128_u sy, cy, ex;
	if (f128_is_inf(x)) {
		if (f128_sign(x)) {
			if (!f128_is_finite(y)) {
				if (f128_is_snan(y))
					feraiseexcept(FE_INVALID);
				*re_out = f128_zero(0);
				*im_out = f128_zero(0);
				return;
			}
			__f128_sincos(y, &sy, &cy);
			*re_out = f128_copysign(f128_zero(0), cy);
			*im_out = f128_copysign(f128_zero(0), sy);
			return;
		}
		if (f128_is_zero(y)) {
			*re_out = f128_inf(0);
			*im_out = y;
			return;
		}
		if (!f128_is_finite(y)) {
			if (f128_is_inf(y) || f128_is_snan(y))
				feraiseexcept(FE_INVALID);
			*re_out = f128_inf(0);
			*im_out = f128_nan(0);
			return;
		}
		__f128_sincos(y, &sy, &cy);
		*re_out = __f128_mul(f128_inf(0), cy);
		*im_out = __f128_mul(f128_inf(0), sy);
		return;
	}
	if (f128_is_nan(x)) {
		f128_u q = f128_canon_nan(x);
		if (f128_is_zero(y)) {
			*re_out = q;
			*im_out = y;
		} else {
			if (f128_is_snan(y))
				feraiseexcept(FE_INVALID);
			*re_out = q;
			*im_out = q;
		}
		return;
	}
	if (!f128_is_finite(y)) {
		if (f128_is_inf(y) || f128_is_snan(y))
			feraiseexcept(FE_INVALID);
		*re_out = f128_nan(0);
		*im_out = f128_nan(0);
		return;
	}
	if (f128_is_zero(y)) {
		*re_out = __f128_exp(x);
		*im_out = y;
		return;
	}
	__f128_sincos(y, &sy, &cy);
	if (__f128_gt(x, __f128_from_i64(11350)) && __f128_le(x, __f128_from_i64(11365))) {
		dd128_u shift = __f128_dd_mul_q(
			(dd128_u){ F128_LN2_HI, F128_LN2_LO }, __f128_from_i64(512));
		f128_u half_ex = __f128_exp_dd(__f128_dd_sub((dd128_u){ x, f128_zero(0) }, shift));
		*re_out = __f128_ldexp(__f128_mul(half_ex, cy), 512);
		*im_out = __f128_ldexp(__f128_mul(half_ex, sy), 512);
		return;
	}
	ex = __f128_exp(x);
	*re_out = __f128_mul(ex, cy);
	*im_out = __f128_mul(ex, sy);
}

cf128_abi_t cexpf128(cf128_abi_t z)
{
	f128_u x, y, re, im;
	cf128_from_abi(z, &x, &y);
	cexp_parts(x, y, &re, &im);
	return cf128_to_abi(re, im);
}

static void ccosh_parts(f128_u x, f128_u y, f128_u *re_out, f128_u *im_out)
{
	f128_u sx, cx, shy, chy;
	if (!f128_is_finite(x) || !f128_is_finite(y)) {
		if (f128_is_inf(x) && f128_is_zero(y)) {
			*re_out = f128_inf(0);
			*im_out = f128_copysign(f128_zero(0), f128_sign(x) ? f128_neg(y) : y);
			return;
		}
		if (f128_is_inf(x) && !f128_is_finite(y)) {
			if (f128_is_inf(y) || f128_is_snan(y))
				feraiseexcept(FE_INVALID);
			*re_out = f128_inf(0);
			*im_out = f128_nan(0);
			return;
		}
		if (f128_is_inf(x)) {
			__f128_sincos(y, &sx, &cx);
			*re_out = __f128_mul(f128_inf(0), cx);
			*im_out = __f128_mul(f128_inf(f128_sign(x)), sx);
			return;
		}
		if (f128_is_zero(x)) {
			if (f128_is_inf(y) || f128_is_snan(y))
				feraiseexcept(FE_INVALID);
			*re_out = f128_nan(0);
			*im_out = f128_zero(0);
			return;
		}
		if (f128_is_nan(x) && f128_is_zero(y)) {
			*re_out = f128_canon_nan(x);
			*im_out = f128_zero(0);
			return;
		}
		if (f128_is_snan(x) || f128_is_snan(y))
			feraiseexcept(FE_INVALID);
		*re_out = f128_nan(0);
		*im_out = f128_nan(0);
		return;
	}
	if (f128_is_zero(y)) {
		*re_out = __f128_cosh(x);
		*im_out = f128_is_zero(x) ? f128_zero(0) : __f128_mul(y, __f128_sinh(x));
		return;
	}
	if (f128_is_zero(x)) {
		__f128_sincos(y, &sx, &cx);
		*re_out = cx;
		*im_out = f128_copysign(f128_zero(0), __f128_mul(x, sx));
		return;
	}
	__f128_sincos(y, &sx, &cx);
	shy = __f128_sinh(x);
	chy = __f128_cosh(x);
	*re_out = __f128_mul(chy, cx);
	*im_out = __f128_mul(shy, sx);
}

cf128_abi_t ccosf128(cf128_abi_t z)
{
	/* cos(x + iy) = cosh(-y + ix) */
	f128_u x, y, re, im;
	cf128_from_abi(z, &x, &y);
	ccosh_parts(f128_neg(y), x, &re, &im);
	return cf128_to_abi(re, im);
}

cf128_abi_t csinf128(cf128_abi_t z)
{
	/* sin(x + iy) = sin(x)*cosh(y) + i*cos(x)*sinh(y) */
	f128_u x, y, sx, cx, shy, chy, re, im;
	cf128_from_abi(z, &x, &y);

	if (f128_is_zero(y)) {
		return cf128_to_abi(__f128_sin(x), y);
	}
	if (f128_is_inf(y)) {
		if (f128_is_zero(x))
			return cf128_to_abi(x, y);
		if (!f128_is_finite(x)) {
			if (f128_is_inf(x) || f128_is_snan(x))
				feraiseexcept(FE_INVALID);
			return cf128_to_abi(f128_nan(0), f128_inf(0));
		}
		__f128_sincos(x, &sx, &cx);
		return cf128_to_abi(__f128_mul(f128_inf(0), sx), __f128_mul(y, cx));
	}
	if (f128_is_nan(y)) {
		f128_u q = f128_canon_nan(y);
		if (f128_is_zero(x))
			return cf128_to_abi(x, q);
		if (f128_is_snan(x))
			feraiseexcept(FE_INVALID);
		return cf128_to_abi(q, q);
	}
	if (!f128_is_finite(x)) {
		if (f128_is_inf(x) || f128_is_snan(x))
			feraiseexcept(FE_INVALID);
		return cf128_to_abi(f128_nan(0), f128_nan(0));
	}
	__f128_sincos(x, &sx, &cx);
	shy = __f128_sinh(y);
	chy = __f128_cosh(y);
	re = __f128_mul(sx, chy);
	im = __f128_mul(cx, shy);
	return cf128_to_abi(re, im);
}

cf128_abi_t ctanf128(cf128_abi_t z)
{
	f128_u x, y, ay, sx, cx, shy, chy, den, re, im;
	cf128_from_abi(z, &x, &y);

	if (f128_is_inf(y)) {
		if (f128_is_finite(x))
			__f128_sincos(__f128_ldexp(x, 1), &sx, &cx);
		else {
			if (f128_is_snan(x))
				feraiseexcept(FE_INVALID);
			sx = f128_zero(0);
		}
		return cf128_to_abi(f128_copysign(f128_zero(0), sx), f128_one(f128_sign(y)));
	}
	if (!f128_is_finite(x)) {
		if ((f128_is_inf(x) && f128_is_finite(y)) || f128_is_snan(x) || f128_is_snan(y))
			feraiseexcept(FE_INVALID);
		return cf128_to_abi(f128_nan(0), f128_nan(0));
	}
	if (f128_is_nan(y)) {
		f128_u q = f128_canon_nan(y);
		return cf128_to_abi(q, q);
	}
	if (f128_is_zero(y))
		return cf128_to_abi(__f128_tan(x), y);

	ay = f128_abs(y);
	__f128_sincos(x, &sx, &cx);
	if (__f128_gt(ay, __f128_from_i64(42))) {
		/* 4 * sin(x) * cos(x) * exp(-2|y|) */
		f128_u em2 = __f128_lt(ay, __f128_from_i64(5700))
			? __f128_exp(f128_neg(__f128_ldexp(ay, 1))) : f128_zero(0);
		re = __f128_ldexp(__f128_mul(__f128_mul(sx, cx), em2), 2);
		im = f128_one(f128_sign(y));
		return cf128_to_abi(re, im);
	}
	shy = __f128_sinh(y);
	chy = __f128_cosh(y);
	den = __f128_add(__f128_mul(cx, cx), __f128_mul(shy, shy));
	re = __f128_div(__f128_mul(sx, cx), den);
	im = __f128_div(__f128_mul(shy, chy), den);
	return cf128_to_abi(re, im);
}

cf128_abi_t cpowf128(cf128_abi_t x_in, cf128_abi_t y_in)
{
	f128_u xr, xi, yr, yi, lr, li, pr, pi, re, im;
	cf128_from_abi(x_in, &xr, &xi);
	cf128_from_abi(y_in, &yr, &yi);

	if (f128_is_zero(yr) && f128_is_zero(yi) &&
	    !f128_is_snan(xr) && !f128_is_snan(xi))
		return cf128_to_abi(f128_one(0), f128_zero(0));
	if (f128_is_zero(xr) && f128_is_zero(xi) && f128_is_finite(yr) && f128_is_finite(yi)) {
		if (__f128_gt(yr, f128_zero(0)))
			return cf128_to_abi(f128_zero(0), f128_zero(0));
		if (__f128_lt(yr, f128_zero(0)) && f128_is_zero(yi)) {
			feraiseexcept(FE_DIVBYZERO);
			return cf128_to_abi(f128_inf(0), f128_zero(0));
		}
	}
	clog_parts(xr, xi, &lr, &li);
	if (f128_is_nan(lr) || f128_is_nan(li) || f128_is_nan(yr) || f128_is_nan(yi)) {
		if (f128_is_snan(yr) || f128_is_snan(yi))
			feraiseexcept(FE_INVALID);
		return cf128_to_abi(f128_nan(0), f128_nan(0));
	}
	/* (yr + i*yi) * (lr + i*li) */
	pr = __f128_fma(yr, lr, f128_neg(__f128_mul(yi, li)));
	pi = __f128_fma(yr, li, __f128_mul(yi, lr));
	cexp_parts(pr, pi, &re, &im);
	return cf128_to_abi(re, im);
}
