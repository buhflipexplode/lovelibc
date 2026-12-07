#include "f128_soft.h"

/*
 * Cylindrical Bessel functions of the first (J_0, J_1, J_n) and second
 * (Y_0, Y_1, Y_n) kinds for IEEE-754 binary128.
 *
 * Strategy:
 *   1. |x| < 44 : Ascending power series in -(x/2)^2 with harmonic-number
 *                 sums H_k = sum_{j=1..k} 1/j for Neumann functions Y_0, Y_1.
 *   2. |x| >= 44: Hankel's asymptotic expansion with phase chi = x - pi/4
 *                 reduced modulo pi/2 in double-quad precision.
 *   3. Order n  : Upward three-term recurrence when |x| > n (and for all Y_n),
 *                 and Miller's downward recurrence normalized against
 *                 max(|J_0|, |J_1|) when |x| <= n to avoid forward instability.
 */

static void bessel_series_01(f128_u ax, dd128_u *j0o, dd128_u *y0o,
	dd128_u *j1o, dd128_u *y1o, int want_y)
{
	dd128_u one = dd128_from_q(f128_one(0));
	dd128_u x = dd128_from_q(ax);
	dd128_u halfx = dd128_from_q(__f128_ldexp(ax, -1));
	dd128_u u = dd128_neg(__f128_dd_mul(halfx, halfx));
	dd128_u j0 = one, t0 = one;
	dd128_u j1 = one, t1 = one;
	dd128_u H = { f128_zero(0), f128_zero(0) };
	dd128_u sy0 = { f128_zero(0), f128_zero(0) };
	dd128_u sy1 = one; /* k = 0 term: H_0 + H_1 = 1 */
	dd128_u invk = one;
	f128_u eps = __f128_ldexp(f128_one(0), -135);
	int k;

	for (k = 1; k <= 140; k++) {
		dd128_u kk = dd128_from_q(__f128_from_i64((int64_t)k * k));
		dd128_u kkp1 = dd128_from_q(__f128_from_i64((int64_t)k * (k + 1)));

		t0 = __f128_dd_div(__f128_dd_mul(t0, u), kk);
		j0 = __f128_dd_add(j0, t0);

		t1 = __f128_dd_div(__f128_dd_mul(t1, u), kkp1);
		j1 = __f128_dd_add(j1, t1);

		if (want_y) {
			dd128_u invkp1 = __f128_dd_div(one, dd128_from_q(__f128_from_i64(k + 1)));
			dd128_u Hnext;

			H = __f128_dd_add(H, invk);
			Hnext = __f128_dd_add(H, invkp1);
			sy0 = __f128_dd_add(sy0, __f128_dd_mul(H, t0));
			sy1 = __f128_dd_add(sy1, __f128_dd_mul(__f128_dd_add(H, Hnext), t1));
			invk = invkp1;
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

/* Evaluate Hankel asymptotic P_v(x), Q_v(x) with mu = 4*v^2 (0 for v=0, 4 for v=1) */
static void hankel_pq(dd128_u x, int mu, dd128_u *Pout, dd128_u *Qout)
{
	dd128_u eight_x = __f128_dd_mul_q(x, __f128_from_i64(8));
	dd128_u P = dd128_from_q(f128_one(0));
	dd128_u Q = { f128_zero(0), f128_zero(0) };
	dd128_u t = P;
	f128_u eps = __f128_ldexp(f128_one(0), -130);
	int m;

	for (m = 1; m <= 120; m++) {
		int64_t odd = 2 * (int64_t)m - 1;
		dd128_u num = dd128_from_q(__f128_from_i64((int64_t)mu - odd * odd));
		dd128_u den = __f128_dd_mul_q(eight_x, __f128_from_i64(m));
		dd128_u tn = __f128_dd_div(__f128_dd_mul(t, num), den);

		/* Stop before asymptotic series diverges past its minimum term */
		if (__f128_gt(f128_abs(tn.hi), f128_abs(t.hi)))
			break;
		t = tn;
		if ((m & 1) == 0) {
			P = ((m / 2) & 1) == 0 ? __f128_dd_add(P, t) : __f128_dd_sub(P, t);
		} else {
			Q = (((m - 1) / 2) & 1) == 0 ? __f128_dd_add(Q, t) : __f128_dd_sub(Q, t);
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
	dd128_u ck = __f128_cos_kernel_dd(r_chi);
	dd128_u schi, cchi, scale, p0, q0, p1, q1;

	f128_sincos_quadrant(n, sk, ck, &schi, &cchi);

	/* Compute sqrt(2 / (pi * ax)) to double-quad precision via one Newton step */
	{
		dd128_u twopi_x = __f128_dd_div(
			__f128_dd_mul_q((dd128_u){ F128_INV_PI_HI, F128_INV_PI_LO }, f128_two(0)),
			dd128_from_q(ax));
		dd128_u sdd = dd128_from_q(__f128_sqrt(twopi_x.hi));
		dd128_u q = __f128_dd_div(twopi_x, sdd);
		scale = __f128_dd_mul_q(__f128_dd_add(sdd, q), f128_half(0));
	}

	hankel_pq(dd128_from_q(ax), 0, &p0, &q0);
	hankel_pq(dd128_from_q(ax), 4, &p1, &q1);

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

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	ax = f128_abs(x);
	if (f128_is_zero(ax))
		return f128_one(0);
	if (f128_is_inf(ax))
		return f128_zero(0);
	bessel_01(ax, &j0, &y0, &j1, &y1, 0);
	return dd128_sum(j0);
}

hidden f128_u __f128_j1(f128_u x)
{
	dd128_u j0, y0, j1, y1;
	f128_u ax, r;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	ax = f128_abs(x);
	if (f128_is_zero(ax))
		return x;
	if (f128_is_inf(ax))
		return f128_zero(0);
	bessel_01(ax, &j0, &y0, &j1, &y1, 0);
	r = dd128_sum(j1);
	return f128_sign(x) ? f128_neg(r) : r;
}

hidden f128_u __f128_y0(f128_u x)
{
	dd128_u j0, y0, j1, y1;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_zero(x))
		return __f128_pole(1);
	if (f128_sign(x))
		return __f128_domain(x);
	if (f128_is_inf(x))
		return f128_zero(0);
	bessel_01(x, &j0, &y0, &j1, &y1, 1);
	return dd128_sum(y0);
}

hidden f128_u __f128_y1(f128_u x)
{
	dd128_u j0, y0, j1, y1;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (f128_is_zero(x))
		return __f128_pole(1);
	if (f128_sign(x))
		return __f128_domain(x);
	if (f128_is_inf(x))
		return f128_zero(0);
	bessel_01(x, &j0, &y0, &j1, &y1, 1);
	return dd128_sum(y1);
}

hidden f128_u __f128_jn(int n, f128_u x)
{
	unsigned int un;
	int neg_res;
	f128_u ax, res;
	dd128_u j0, y0, j1, y1;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (n == 0)
		return __f128_j0(x);
	if (n == 1)
		return __f128_j1(x);

	un = n < 0 ? (unsigned int)(-(n + 1)) + 1U : (unsigned int)n;
	neg_res = ((n < 0) ^ f128_sign(x)) && (un & 1U);
	ax = f128_abs(x);

	if (f128_is_zero(ax) || f128_is_inf(ax))
		return f128_zero(neg_res && f128_is_zero(ax) && f128_sign(x));

	if (__f128_gt(ax, __f128_from_u64(un))) {
		dd128_u a, b, invx;
		unsigned int k;

		bessel_01(ax, &j0, &y0, &j1, &y1, 0);
		a = j0;
		b = j1;
		invx = __f128_dd_div(dd128_from_q(f128_one(0)), dd128_from_q(ax));
		for (k = 1; k < un; k++) {
			dd128_u c = __f128_dd_sub(
				__f128_dd_mul(__f128_dd_mul_q(invx, __f128_from_u64(2U * k)), b),
				a);
			a = b;
			b = c;
		}
		res = dd128_sum(b);
		return neg_res ? f128_neg(res) : res;
	}

	/* Miller downward recurrence J_{k-1} = (2k/x)*J_k - J_{k+1} for |x| <= n */
	{
		unsigned int m, k;
		dd128_u a, b, tgt = { f128_zero(0), f128_zero(0) };
		dd128_u invx = __f128_dd_div(dd128_from_q(f128_one(0)), dd128_from_q(ax));
		f128_u big = __f128_ldexp(f128_one(0), 500);
		f128_u ln_est;
		double xd = __f128_to_double(ax);
		int extra;

		/* Stirling upper bound |J_n(x)| <= (e*x / (2n))^n to catch deep underflow */
		ln_est = __f128_mul(__f128_from_u64(un),
			__f128_add(__f128_log(__f128_div(ax, __f128_from_u64(2ULL * un))), f128_one(0)));
		if (__f128_lt(ln_est, __f128_from_i64(-11460)))
			return __f128_underflow(f128_zero(neg_res));

		if (xd <= 0.0)
			xd = 1e-300;
		extra = 110 + (int)(120.0 / (xd < (double)un ? (1.0 + 0.5 * (double)un / (xd + 1.0)) : 0.25));
		if (un > 400 && extra < (int)(un / 6U))
			extra = (int)(un / 6U);
		if (extra < 120)
			extra = 120;
		if (extra > 1200)
			extra = 1200;
		m = un + (unsigned int)extra;
		if (m & 1U)
			m++;

		a = dd128_from_q(f128_one(0));
		b = (dd128_u){ f128_zero(0), f128_zero(0) };
		for (k = m; k > 0; k--) {
			dd128_u c = __f128_dd_sub(
				__f128_dd_mul(__f128_dd_mul_q(invx, __f128_from_u64(2U * k)), a),
				b);
			if (k == un)
				tgt = a;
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

		/* At loop end (k = 1), a holds unnormalized J_0 and b holds unnormalized J_1 */
		bessel_01(ax, &j0, &y0, &j1, &y1, 0);
		{
			dd128_u ratio = __f128_ge(f128_abs(j0.hi), f128_abs(j1.hi))
				? __f128_dd_div(j0, a) : __f128_dd_div(j1, b);
			res = dd128_sum(__f128_dd_mul(tgt, ratio));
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

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (n == 0)
		return __f128_y0(x);
	if (n == 1)
		return __f128_y1(x);

	un = n < 0 ? (unsigned int)(-(n + 1)) + 1U : (unsigned int)n;
	neg_res = (n < 0) && (un & 1U);

	if (f128_is_zero(x))
		return __f128_pole(neg_res ? 0 : 1);
	if (f128_sign(x))
		return __f128_domain(x);
	if (f128_is_inf(x))
		return f128_zero(0);

	bessel_01(x, &j0, &y0, &j1, &y1, 1);
	a = y0;
	b = y1;
	invx = __f128_dd_div(dd128_from_q(f128_one(0)), dd128_from_q(x));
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
	res = dd128_sum(b);
	if (f128_is_inf(res))
		errno = ERANGE;
	return neg_res ? f128_neg(res) : res;
}

f128_abi_t j0f128(f128_abi_t x) { return f128_to_abi(__f128_j0(f128_from_abi(x))); }
f128_abi_t j1f128(f128_abi_t x) { return f128_to_abi(__f128_j1(f128_from_abi(x))); }
f128_abi_t jnf128(int n, f128_abi_t x) { return f128_to_abi(__f128_jn(n, f128_from_abi(x))); }
f128_abi_t y0f128(f128_abi_t x) { return f128_to_abi(__f128_y0(f128_from_abi(x))); }
f128_abi_t y1f128(f128_abi_t x) { return f128_to_abi(__f128_y1(f128_from_abi(x))); }
f128_abi_t ynf128(int n, f128_abi_t x) { return f128_to_abi(__f128_yn(n, f128_from_abi(x))); }
