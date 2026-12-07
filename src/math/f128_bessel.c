#include "f128_soft.h"

/* 2 / sqrt(2) = sqrt(2) not needed; use rem_pio2 + r - pi/4 directly */
static void bessel_series_01(f128_u ax, dd128_u *j0o, dd128_u *y0o,
	dd128_u *j1o, dd128_u *y1o, int want_y)
{
	dd128_u x = { ax, f128_zero(0) };
	dd128_u halfx = { __f128_ldexp(ax, -1), f128_zero(0) };
	dd128_u u = __f128_dd_mul(halfx, halfx);
	dd128_u j0 = { f128_one(0), f128_zero(0) };
	dd128_u t0 = { f128_one(0), f128_zero(0) };
	dd128_u j1 = { f128_one(0), f128_zero(0) };
	dd128_u t1 = { f128_one(0), f128_zero(0) };
	dd128_u H = { f128_zero(0), f128_zero(0) };
	dd128_u sy0 = { f128_zero(0), f128_zero(0) };
	dd128_u sy1 = { f128_one(0), f128_zero(0) }; /* k=0: H0 + H1 = 1 */
	f128_u eps = __f128_ldexp(f128_one(0), -135);
	int k;

	u.hi = f128_neg(u.hi);
	u.lo = f128_neg(u.lo);

	for (k = 1; k <= 140; k++) {
		dd128_u invk = __f128_dd_div((dd128_u){ f128_one(0), f128_zero(0) },
			(dd128_u){ __f128_from_i64(k), f128_zero(0) });
		dd128_u invkp1 = __f128_dd_div((dd128_u){ f128_one(0), f128_zero(0) },
			(dd128_u){ __f128_from_i64(k + 1), f128_zero(0) });
		dd128_u kk = { __f128_from_i64((int64_t)k * k), f128_zero(0) };
		dd128_u kkp1 = { __f128_from_i64((int64_t)k * (k + 1)), f128_zero(0) };
		dd128_u Hnext;

		t0 = __f128_dd_div(__f128_dd_mul(t0, u), kk);
		j0 = __f128_dd_add(j0, t0);

		t1 = __f128_dd_div(__f128_dd_mul(t1, u), kkp1);
		j1 = __f128_dd_add(j1, t1);

		if (want_y) {
			H = __f128_dd_add(H, invk);
			Hnext = __f128_dd_add(H, invkp1);
			sy0 = __f128_dd_add(sy0, __f128_dd_mul(H, t0));
			sy1 = __f128_dd_add(sy1, __f128_dd_mul(__f128_dd_add(H, Hnext), t1));
		}

		if (__f128_lt(f128_abs(t0.hi), eps) && __f128_lt(f128_abs(t1.hi), eps))
			break;
	}

	j1 = __f128_dd_mul(j1, halfx);
	*j0o = j0;
	*j1o = j1;

	if (want_y) {
		dd128_u lnh = __f128_log_dd(halfx.hi);
		dd128_u lnhg = __f128_dd_add(lnh, (dd128_u){ F128_EULER_HI, F128_EULER_LO });
		dd128_u invpi = { F128_INV_PI_HI, F128_INV_PI_LO };
		dd128_u twopi = __f128_dd_mul_q(invpi, f128_two(0));

		sy1 = __f128_dd_mul(sy1, halfx);
		*y0o = __f128_dd_mul(twopi, __f128_dd_sub(__f128_dd_mul(lnhg, j0), sy0));
		*y1o = __f128_dd_sub(
			__f128_dd_sub(__f128_dd_mul(twopi, __f128_dd_mul(lnhg, j1)),
				__f128_dd_mul(invpi, sy1)),
			__f128_dd_div(twopi, x));
	}
}

static dd128_u cos_kernel_dd_b(dd128_u r)
{
	dd128_u r2 = __f128_dd_mul(r, r);
	dd128_u p = { f128_one(0), f128_zero(0) };
	dd128_u one = { f128_one(0), f128_zero(0) };
	int k;
	for (k = 28; k >= 2; k -= 2) {
		dd128_u d = { __f128_from_i64(k * (k - 1)), f128_zero(0) };
		p = __f128_dd_sub(one, __f128_dd_div(__f128_dd_mul(p, r2), d));
	}
	return p;
}

static void hankel_pq(dd128_u x, int mu, dd128_u *Pout, dd128_u *Qout)
{
	dd128_u eight_x = __f128_dd_mul_q(x, __f128_from_i64(8));
	dd128_u P = { f128_one(0), f128_zero(0) };
	dd128_u Q = { f128_zero(0), f128_zero(0) };
	dd128_u t = { f128_one(0), f128_zero(0) };
	f128_u eps = __f128_ldexp(f128_one(0), -130);
	int m;

	for (m = 1; m <= 120; m++) {
		int64_t odd = 2 * (int64_t)m - 1;
		int64_t num_i = (int64_t)mu - odd * odd;
		dd128_u num = { __f128_from_i64(num_i), f128_zero(0) };
		dd128_u den = __f128_dd_mul_q(eight_x, __f128_from_i64(m));
		dd128_u tn = __f128_dd_div(__f128_dd_mul(t, num), den);
		if (__f128_gt(f128_abs(tn.hi), f128_abs(t.hi)))
			break;
		t = tn;
		if ((m & 1) == 0) {
			if (((m / 2) & 1) == 0) P = __f128_dd_add(P, t);
			else P = __f128_dd_sub(P, t);
		} else {
			if ((((m - 1) / 2) & 1) == 0) Q = __f128_dd_add(Q, t);
			else Q = __f128_dd_sub(Q, t);
		}
		if (__f128_lt(f128_abs(t.hi), eps))
			break;
	}
	*Pout = P;
	*Qout = Q;
}

static void bessel_hankel_01(f128_u ax, dd128_u *j0o, dd128_u *y0o,
	dd128_u *j1o, dd128_u *y1o)
{
	f128_u rhi, rlo;
	int n = __f128_rem_pio2(ax, &rhi, &rlo);
	dd128_u r_chi = __f128_dd_sub((dd128_u){ rhi, rlo },
		(dd128_u){ F128_PI_4_HI, F128_PI_4_LO });
	dd128_u sk = __f128_sin_kernel_dd(r_chi);
	dd128_u ck = cos_kernel_dd_b(r_chi);
	dd128_u schi, cchi, scale, p0, q0, p1, q1;

	switch (n & 3) {
	case 0: schi = sk; cchi = ck; break;
	case 1: schi = ck; cchi = (dd128_u){ f128_neg(sk.hi), f128_neg(sk.lo) }; break;
	case 2: schi = (dd128_u){ f128_neg(sk.hi), f128_neg(sk.lo) }; cchi = (dd128_u){ f128_neg(ck.hi), f128_neg(ck.lo) }; break;
	default: schi = (dd128_u){ f128_neg(ck.hi), f128_neg(ck.lo) }; cchi = sk; break;
	}

	{
		dd128_u twopi_x = __f128_dd_div(
			__f128_dd_mul_q((dd128_u){ F128_INV_PI_HI, F128_INV_PI_LO }, f128_two(0)),
			(dd128_u){ ax, f128_zero(0) });
		f128_u s0 = __f128_sqrt(twopi_x.hi);
		/* 1 step Newton in dd for sqrt(twopi_x) */
		dd128_u sdd = { s0, f128_zero(0) };
		dd128_u q = __f128_dd_div(twopi_x, sdd);
		scale = __f128_dd_mul_q(__f128_dd_add(sdd, q), f128_half(0));
	}

	hankel_pq((dd128_u){ ax, f128_zero(0) }, 0, &p0, &q0);
	hankel_pq((dd128_u){ ax, f128_zero(0) }, 4, &p1, &q1);

	*j0o = __f128_dd_mul(scale, __f128_dd_sub(__f128_dd_mul(p0, cchi), __f128_dd_mul(q0, schi)));
	*y0o = __f128_dd_mul(scale, __f128_dd_add(__f128_dd_mul(p0, schi), __f128_dd_mul(q0, cchi)));
	*j1o = __f128_dd_mul(scale, __f128_dd_add(__f128_dd_mul(p1, schi), __f128_dd_mul(q1, cchi)));
	*y1o = __f128_dd_mul(scale, __f128_dd_sub(__f128_dd_mul(q1, schi), __f128_dd_mul(p1, cchi)));
}

static void bessel_01(f128_u ax, dd128_u *j0o, dd128_u *y0o,
	dd128_u *j1o, dd128_u *y1o, int want_y)
{
	if (__f128_lt(ax, __f128_from_i64(44)))
		bessel_series_01(ax, j0o, y0o, j1o, y1o, want_y);
	else
		bessel_hankel_01(ax, j0o, y0o, j1o, y1o);
}

hidden f128_u __f128_j0(f128_u x)
{
	dd128_u j0, y0, j1, y1;
	f128_u ax;
	if (f128_is_nan(x)) return f128_canon_nan(x);
	ax = f128_abs(x);
	if (f128_is_zero(ax)) return f128_one(0);
	if (f128_is_inf(ax)) return f128_zero(0);
	bessel_01(ax, &j0, &y0, &j1, &y1, 0);
	return __f128_add(j0.hi, j0.lo);
}

hidden f128_u __f128_j1(f128_u x)
{
	dd128_u j0, y0, j1, y1;
	f128_u ax, r;
	if (f128_is_nan(x)) return f128_canon_nan(x);
	ax = f128_abs(x);
	if (f128_is_zero(ax)) return x;
	if (f128_is_inf(ax)) return f128_zero(0);
	bessel_01(ax, &j0, &y0, &j1, &y1, 0);
	r = __f128_add(j1.hi, j1.lo);
	return f128_sign(x) ? f128_neg(r) : r;
}

hidden f128_u __f128_y0(f128_u x)
{
	dd128_u j0, y0, j1, y1;
	if (f128_is_nan(x)) return f128_canon_nan(x);
	if (f128_is_zero(x)) return __f128_pole(1);
	if (f128_sign(x)) return __f128_domain(x);
	if (f128_is_inf(x)) return f128_zero(0);
	bessel_01(x, &j0, &y0, &j1, &y1, 1);
	return __f128_add(y0.hi, y0.lo);
}

hidden f128_u __f128_y1(f128_u x)
{
	dd128_u j0, y0, j1, y1;
	if (f128_is_nan(x)) return f128_canon_nan(x);
	if (f128_is_zero(x)) return __f128_pole(1);
	if (f128_sign(x)) return __f128_domain(x);
	if (f128_is_inf(x)) return f128_zero(0);
	bessel_01(x, &j0, &y0, &j1, &y1, 1);
	return __f128_add(y1.hi, y1.lo);
}

hidden f128_u __f128_jn(int n, f128_u x)
{
	unsigned int un;
	int neg_res;
	f128_u ax, res;
	dd128_u j0, y0, j1, y1;

	if (f128_is_nan(x)) return f128_canon_nan(x);
	if (n == 0) return __f128_j0(x);
	if (n == 1) return __f128_j1(x);

	un = n < 0 ? (unsigned int)(-(n + 1)) + 1U : (unsigned int)n;
	neg_res = ((n < 0) ^ f128_sign(x)) && (un & 1U);
	ax = f128_abs(x);

	if (f128_is_zero(ax) || f128_is_inf(ax))
		return f128_zero(neg_res && f128_is_zero(ax) && (f128_sign(x) ? 1 : 0));

	if (__f128_gt(ax, __f128_from_u64(un))) {
		/* Forward recurrence from J_0(ax), J_1(ax) */
		dd128_u a, b, invx;
		unsigned int k;
		bessel_01(ax, &j0, &y0, &j1, &y1, 0);
		a = j0;
		b = j1;
		invx = __f128_dd_div((dd128_u){ f128_one(0), f128_zero(0) },
			(dd128_u){ ax, f128_zero(0) });
		for (k = 1; k < un; k++) {
			dd128_u c = __f128_dd_sub(
				__f128_dd_mul(__f128_dd_mul_q(invx, __f128_from_u64(2U * k)), b),
				a);
			a = b;
			b = c;
		}
		res = __f128_add(b.hi, b.lo);
		return neg_res ? f128_neg(res) : res;
	}

	/* Backward Miller recurrence when ax <= un */
	{
		unsigned int m, k;
		dd128_u a, b, tgt = { f128_zero(0), f128_zero(0) };
		dd128_u invx = __f128_dd_div((dd128_u){ f128_one(0), f128_zero(0) },
			(dd128_u){ ax, f128_zero(0) });
		f128_u big = __f128_ldexp(f128_one(0), 500);
		f128_u ln_est;
		double xd = __f128_to_double(ax);
		int extra;

		/* Early underflow check: |J_n(x)| <= (x/2)^n / n! */
		ln_est = __f128_mul(__f128_from_u64(un),
			__f128_add(__f128_log(__f128_div(ax, __f128_from_u64(2ULL * un))), f128_one(0)));
		if (__f128_lt(ln_est, __f128_from_i64(-11460)))
			return __f128_underflow(f128_zero(neg_res));

		/* Number of guard steps above un so downward Miller converges to >130 bits */
		if (xd <= 0.0) xd = 1e-300;
		extra = 110 + (int)(120.0 / (xd < (double)un ? (1.0 + 0.5 * (double)un / (xd + 1.0)) : 0.25));
		if (un > 400 && extra < (int)(un / 6U)) extra = (int)(un / 6U);
		if (extra < 120) extra = 120;
		if (extra > 1200) extra = 1200;
		m = un + (unsigned int)extra;
		if (m & 1U) m++;

		a = (dd128_u){ f128_one(0), f128_zero(0) };
		b = (dd128_u){ f128_zero(0), f128_zero(0) };
		for (k = m; k > 0; k--) {
			dd128_u c = __f128_dd_sub(
				__f128_dd_mul(__f128_dd_mul_q(invx, __f128_from_u64(2U * k)), a),
				b);
			if (k == un) tgt = a;
			b = a;
			a = c;
			if (__f128_gt(f128_abs(a.hi), big)) {
				a.hi = __f128_ldexp(a.hi, -500);
				a.lo = __f128_ldexp(a.lo, -500);
				b.hi = __f128_ldexp(b.hi, -500);
				b.lo = __f128_ldexp(b.lo, -500);
				tgt.hi = __f128_ldexp(tgt.hi, -500);
				tgt.lo = __f128_ldexp(tgt.lo, -500);
			}
		}
		/* Now b == unscaled J_0, a_prev (not needed) wait: loop ended k=1 -> b holds k=1 (J_1) or a holds k=0 (J_0)! */
		/* Trace: when k=1, c = (2/x)*a_1 - b_2 = a_0; b = a_1; a = a_0! */
		bessel_01(ax, &j0, &y0, &j1, &y1, 0);
		{
			dd128_u ratio;
			if (__f128_ge(f128_abs(j0.hi), f128_abs(j1.hi)))
				ratio = __f128_dd_div(j0, a);
			else
				ratio = __f128_dd_div(j1, b);
			tgt = __f128_dd_mul(tgt, ratio);
			res = __f128_add(tgt.hi, tgt.lo);
		}
		if (f128_is_zero(res))
			return __f128_underflow(f128_zero(neg_res));
		return neg_res ? f128_neg(res) : res;
	}
}

hidden f128_u __f128_yn(int n, f128_u x)
{
	unsigned int un, k;
	int neg_res;
	dd128_u j0, y0, j1, y1, a, b, invx;
	f128_u res;

	if (f128_is_nan(x)) return f128_canon_nan(x);
	if (n == 0) return __f128_y0(x);
	if (n == 1) return __f128_y1(x);

	un = n < 0 ? (unsigned int)(-(n + 1)) + 1U : (unsigned int)n;
	neg_res = (n < 0) && (un & 1U);

	if (f128_is_zero(x)) return __f128_pole(neg_res ? 0 : 1);
	if (f128_sign(x)) return __f128_domain(x);
	if (f128_is_inf(x)) return f128_zero(0);

	bessel_01(x, &j0, &y0, &j1, &y1, 1);
	a = y0;
	b = y1;
	invx = __f128_dd_div((dd128_u){ f128_one(0), f128_zero(0) },
		(dd128_u){ x, f128_zero(0) });
	for (k = 1; k < un; k++) {
		dd128_u c = __f128_dd_sub(
			__f128_dd_mul(__f128_dd_mul_q(invx, __f128_from_u64(2U * k)), b),
			a);
		a = b;
		b = c;
		if (f128_is_inf(b.hi)) {
			errno = ERANGE;
			return f128_inf(f128_sign(b.hi) ^ neg_res);
		}
	}
	res = __f128_add(b.hi, b.lo);
	if (f128_is_inf(res)) errno = ERANGE;
	return neg_res ? f128_neg(res) : res;
}

f128_abi_t j0f128(f128_abi_t x) { return f128_to_abi(__f128_j0(f128_from_abi(x))); }
f128_abi_t j1f128(f128_abi_t x) { return f128_to_abi(__f128_j1(f128_from_abi(x))); }
f128_abi_t jnf128(int n, f128_abi_t x) { return f128_to_abi(__f128_jn(n, f128_from_abi(x))); }
f128_abi_t y0f128(f128_abi_t x) { return f128_to_abi(__f128_y0(f128_from_abi(x))); }
f128_abi_t y1f128(f128_abi_t x) { return f128_to_abi(__f128_y1(f128_from_abi(x))); }
f128_abi_t ynf128(int n, f128_abi_t x) { return f128_to_abi(__f128_yn(n, f128_from_abi(x))); }
