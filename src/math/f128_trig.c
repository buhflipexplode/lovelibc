#include "f128_soft.h"

static const f128_u atan_tbl_hi[9] = {
	F128_C(0x0000000000000000ULL, 0x0000000000000000ULL),
	F128_C(0x3ffbfd5ba9aac2f6ULL, 0xdc65912f313e7d11ULL),
	F128_C(0x3ffcf5b75f92c80dULL, 0xd62adb8f3debef44ULL),
	F128_C(0x3ffd6f61941e4defULL, 0x08e715464245b9fdULL),
	F128_C(0x3ffddac670561bb4ULL, 0xf68adfc88bd97875ULL),
	F128_C(0x3ffe1e00babdefebULL, 0x3f36b906bc2ccb88ULL),
	F128_C(0x3ffe4978fa3269eeULL, 0x12483350fe548afbULL),
	F128_C(0x3ffe700a7c578463ULL, 0x3ce7965b4aa42149ULL),
	F128_C(0x3ffe921fb54442d1ULL, 0x8469898cc51701b8ULL),
};

static const f128_u atan_tbl_lo[9] = {
	F128_C(0x0000000000000000ULL, 0x0000000000000000ULL),
	F128_C(0x3f87def1672afb2bULL, 0xb35b245d926aefbfULL),
	F128_C(0x3f897e5aa7fa9038ULL, 0x8b3836b7a3a767c9ULL),
	F128_C(0xbf8bdbe613de3442ULL, 0x8d5d519dc660d1aeULL),
	F128_C(0x3f89a06dc282b0e4ULL, 0xc39be01c59e2dcddULL),
	F128_C(0x3f8cba3c8c533f03ULL, 0x2959bae7a9ed2369ULL),
	F128_C(0x3f8c64f71f84344fULL, 0x7595cf390a43332cULL),
	F128_C(0xbf8cde16142899f7ULL, 0x59c32bfaff6f5505ULL),
	F128_C(0x3f8bcd129024e088ULL, 0xa67cc74020bbea64ULL),
};

hidden dd128_u __f128_sin_kernel_dd(dd128_u r)
{
	dd128_u r2 = __f128_dd_mul(r, r);
	dd128_u p = { f128_one(0), f128_zero(0) };
	dd128_u one = { f128_one(0), f128_zero(0) };
	int k;
	for (k = 29; k >= 3; k -= 2) {
		dd128_u d = { __f128_from_i64(k * (k - 1)), f128_zero(0) };
		p = __f128_dd_sub(one, __f128_dd_div(__f128_dd_mul(p, r2), d));
	}
	return __f128_dd_mul(r, p);
}

static dd128_u cos_kernel_dd(dd128_u r)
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

hidden void __f128_sincos_dd(f128_u x, dd128_u *s_out, dd128_u *c_out)
{
	f128_u rhi, rlo;
	int n = __f128_rem_pio2(x, &rhi, &rlo);
	dd128_u r = { rhi, rlo };
	dd128_u sk = __f128_sin_kernel_dd(r);
	dd128_u ck = cos_kernel_dd(r);
	switch (n & 3) {
	case 0:
		*s_out = sk;
		*c_out = ck;
		break;
	case 1:
		*s_out = ck;
		*c_out = (dd128_u){ f128_neg(sk.hi), f128_neg(sk.lo) };
		break;
	case 2:
		*s_out = (dd128_u){ f128_neg(sk.hi), f128_neg(sk.lo) };
		*c_out = (dd128_u){ f128_neg(ck.hi), f128_neg(ck.lo) };
		break;
	default:
		*s_out = (dd128_u){ f128_neg(ck.hi), f128_neg(ck.lo) };
		*c_out = sk;
		break;
	}
}

hidden void __f128_sincos(f128_u x, f128_u *s, f128_u *c)
{
	dd128_u sd, cd;
	if (!f128_is_finite(x)) {
		*s = __f128_domain(x);
		*c = *s;
		return;
	}
	if (f128_is_zero(x)) {
		*s = x;
		*c = f128_one(0);
		return;
	}
	__f128_sincos_dd(x, &sd, &cd);
	*s = __f128_add(sd.hi, sd.lo);
	*c = __f128_add(cd.hi, cd.lo);
}

hidden f128_u __f128_sin(f128_u x)
{
	dd128_u sd, cd;
	if (!f128_is_finite(x)) return __f128_domain(x);
	if (f128_is_zero(x)) return x;
	if (__f128_lt(f128_abs(x), __f128_ldexp(f128_one(0), -58))) return x;
	__f128_sincos_dd(x, &sd, &cd);
	return __f128_add(sd.hi, sd.lo);
}

hidden f128_u __f128_cos(f128_u x)
{
	dd128_u sd, cd;
	if (!f128_is_finite(x)) return __f128_domain(x);
	if (f128_is_zero(x)) return f128_one(0);
	__f128_sincos_dd(x, &sd, &cd);
	return __f128_add(cd.hi, cd.lo);
}

hidden f128_u __f128_tan(f128_u x)
{
	dd128_u sd, cd, q;
	if (!f128_is_finite(x)) return __f128_domain(x);
	if (f128_is_zero(x)) return x;
	if (__f128_lt(f128_abs(x), __f128_ldexp(f128_one(0), -58))) return x;
	__f128_sincos_dd(x, &sd, &cd);
	q = __f128_dd_div(sd, cd);
	return __f128_add(q.hi, q.lo);
}

static dd128_u atan_dd(f128_u x)
{
	int sx = f128_sign(x), inv = 0, k;
	f128_u ax = f128_abs(x), ck;
	dd128_u z, num, den, t, t2, s, res;

	if (__f128_gt(ax, f128_one(0))) {
		inv = 1;
		z = __f128_dd_div((dd128_u){ f128_one(0), f128_zero(0) },
			(dd128_u){ ax, f128_zero(0) });
	} else {
		z = (dd128_u){ ax, f128_zero(0) };
	}

	k = (int)__f128_to_double(__f128_round(__f128_ldexp(z.hi, 3)));
	if (k < 0) k = 0;
	if (k > 8) k = 8;
	ck = __f128_ldexp(__f128_from_i64(k), -3);
	num = __f128_dd_sub(z, (dd128_u){ ck, f128_zero(0) });
	den = __f128_dd_add_q(__f128_dd_mul_q(z, ck), f128_one(0));
	t = __f128_dd_div(num, den);

	t2 = __f128_dd_mul(t, t);
	s = (dd128_u){ f128_zero(0), f128_zero(0) };
	for (int i = 33; i >= 1; i -= 2) {
		dd128_u invk = __f128_dd_div((dd128_u){ f128_one(0), f128_zero(0) },
			(dd128_u){ __f128_from_i64(i), f128_zero(0) });
		s = __f128_dd_sub(invk, __f128_dd_mul(t2, s));
	}
	res = __f128_dd_add((dd128_u){ atan_tbl_hi[k], atan_tbl_lo[k] },
		__f128_dd_mul(t, s));
	if (inv)
		res = __f128_dd_sub((dd128_u){ F128_PI_2_HI, F128_PI_2_LO }, res);
	if (sx) {
		res.hi = f128_neg(res.hi);
		res.lo = f128_neg(res.lo);
	}
	return res;
}

hidden f128_u __f128_atan(f128_u x)
{
	dd128_u r;
	if (f128_is_nan(x)) return f128_quiet_nan(x);
	if (f128_is_zero(x)) return x;
	if (f128_is_inf(x))
		return f128_copysign(F128_PI_2_HI, x);
	r = atan_dd(x);
	return __f128_add(r.hi, r.lo);
}

hidden f128_u __f128_atan2(f128_u y, f128_u x)
{
	int sx, sy;
	dd128_u q, a, r;
	if (f128_is_nan(y)) return f128_quiet_nan(y);
	if (f128_is_nan(x)) return f128_quiet_nan(x);
	sx = f128_sign(x);
	sy = f128_sign(y);
	if (f128_is_zero(y))
		return sx ? f128_copysign(F128_PI_HI, y) : y;
	if (f128_is_zero(x))
		return f128_copysign(F128_PI_2_HI, y);
	if (f128_is_inf(x) && f128_is_inf(y)) {
		f128_u k = sx ? __f128_mul(__f128_from_i64(3), F128_PI_4_HI) : F128_PI_4_HI;
		return f128_copysign(k, y);
	}
	if (f128_is_inf(x))
		return sx ? f128_copysign(F128_PI_HI, y) : f128_zero(sy);
	if (f128_is_inf(y))
		return f128_copysign(F128_PI_2_HI, y);

	if (sx == 0) {
		q = __f128_dd_div((dd128_u){ f128_abs(y), f128_zero(0) },
			(dd128_u){ f128_abs(x), f128_zero(0) });
		if (__f128_gt(f128_abs(y), f128_abs(x))) {
			dd128_u inv = __f128_dd_div((dd128_u){ f128_abs(x), f128_zero(0) },
				(dd128_u){ f128_abs(y), f128_zero(0) });
			a = __f128_dd_sub((dd128_u){ F128_PI_2_HI, F128_PI_2_LO },
				atan_dd(__f128_add(inv.hi, inv.lo)));
		} else {
			a = atan_dd(__f128_add(q.hi, q.lo));
		}
		r = a;
	} else {
		q = __f128_dd_div((dd128_u){ f128_abs(y), f128_zero(0) },
			(dd128_u){ f128_abs(x), f128_zero(0) });
		if (__f128_gt(f128_abs(y), f128_abs(x))) {
			dd128_u inv = __f128_dd_div((dd128_u){ f128_abs(x), f128_zero(0) },
				(dd128_u){ f128_abs(y), f128_zero(0) });
			a = __f128_dd_sub((dd128_u){ F128_PI_2_HI, F128_PI_2_LO },
				atan_dd(__f128_add(inv.hi, inv.lo)));
		} else {
			a = atan_dd(__f128_add(q.hi, q.lo));
		}
		r = __f128_dd_sub((dd128_u){ F128_PI_HI, F128_PI_LO }, a);
	}
	return f128_copysign(__f128_add(r.hi, r.lo), y);
}

hidden f128_u __f128_asin(f128_u x)
{
	f128_u ax = f128_abs(x), one = f128_one(0), d, s;
	if (f128_is_nan(x)) return f128_quiet_nan(x);
	if (f128_is_zero(x)) return x;
	if (__f128_gt(ax, one)) return __f128_domain(x);
	if (__f128_eq(ax, one)) return f128_copysign(F128_PI_2_HI, x);
	/* (1 - |x|) * (1 + |x|) avoids catastrophic cancellation near +-1 */
	d = __f128_mul(__f128_sub(one, ax), __f128_add(one, ax));
	s = __f128_sqrt(d);
	return __f128_atan2(x, s);
}

hidden f128_u __f128_acos(f128_u x)
{
	f128_u ax = f128_abs(x), one = f128_one(0), half = f128_half(0);
	f128_u s1, s2;
	if (f128_is_nan(x)) return f128_quiet_nan(x);
	if (__f128_gt(ax, one)) return __f128_domain(x);
	if (__f128_eq(x, one)) return f128_zero(0);
	if (__f128_eq(x, f128_one(1))) return F128_PI_HI;
	/* acos(x) = 2 * atan2(sqrt((1 - x)/2), sqrt((1 + x)/2)) */
	s1 = __f128_sqrt(__f128_mul(half, __f128_sub(one, x)));
	s2 = __f128_sqrt(__f128_mul(half, __f128_add(one, x)));
	return __f128_ldexp(__f128_atan2(s1, s2), 1);
}

f128_abi_t sinf128(f128_abi_t x) { return f128_to_abi(__f128_sin(f128_from_abi(x))); }
f128_abi_t cosf128(f128_abi_t x) { return f128_to_abi(__f128_cos(f128_from_abi(x))); }
f128_abi_t tanf128(f128_abi_t x) { return f128_to_abi(__f128_tan(f128_from_abi(x))); }
f128_abi_t atanf128(f128_abi_t x) { return f128_to_abi(__f128_atan(f128_from_abi(x))); }
f128_abi_t atan2f128(f128_abi_t y, f128_abi_t x) { return f128_to_abi(__f128_atan2(f128_from_abi(y), f128_from_abi(x))); }
f128_abi_t asinf128(f128_abi_t x) { return f128_to_abi(__f128_asin(f128_from_abi(x))); }
f128_abi_t acosf128(f128_abi_t x) { return f128_to_abi(__f128_acos(f128_from_abi(x))); }
