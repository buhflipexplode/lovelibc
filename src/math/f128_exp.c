#include "f128_soft.h"

/*
 * Exponential, logarithmic, power, hypot, and cube-root functions for binary128.
 *
 * Range reduction for exp(x):
 *   Write x = k * (ln 2 / 32) + r with k = round(x * 32 / ln 2) = 32*m + j,
 *   j in [0, 31], and |r| <= ln(2)/64 ~= 0.01083. Subtracting k * (ln 2 / 32)
 *   via a 3-term FMA Cody-Waite split (C_LN2_32_1..3, ~330 bits) leaves r
 *   accurate to double-quad precision; exp(r) - 1 is evaluated by a degree-18
 *   Horner Taylor polynomial and combined with precomputed 2^(j/32) tables.
 *
 * Range reduction for log(x):
 *   Write x = 2^e * m with m in [1, 2), choose nearest 1/32 grid point
 *   c_j = 1 + j/32 (j in [0, 32]), and set u = (m - c_j) / (m + c_j) so
 *   |u| <= 1/64 and log(m / c_j) = 2 * sum_{n=0..9} u^(2n+1) / (2n+1).
 */

#define C_32_INV_LN2 F128_C(0x400471547652b82fULL, 0xe1777d0ffda0d23aULL)
#define C_LN2_32_1   F128_C(0x3ff962e42fefa39eULL, 0xf35793c7673007e6ULL)
#define C_LN2_32_2   F128_C(0xbf852a17e1979b31ULL, 0xace93a4ebe5d148fULL)
#define C_LN2_32_3   F128_C(0x3f13d57d15f3dc3bULL, 0x1036f5d64c2acaa9ULL)

/* Overflow/underflow thresholds: 16384*ln(2) ~= 11356.52, -16494*ln(2) ~= -11432.7 */
#define F128_EXP_MAX_ARG   11357
#define F128_EXP_MIN_ARG   (-11435)
#define F128_EXP2_MAX_ARG  16384
#define F128_EXP2_MIN_ARG  (-16496)

static const f128_u exp2_tbl_hi[32] = {
	F128_C(0x3fff000000000000ULL, 0x0000000000000000ULL),
	F128_C(0x3fff059b0d315857ULL, 0x43ae7c548eb68ca4ULL),
	F128_C(0x3fff0b5586cf9890ULL, 0xf6298b92b71842aaULL),
	F128_C(0x3fff11301d0125b5ULL, 0x0a4ebbf1aed9318dULL),
	F128_C(0x3fff172b83c7d517ULL, 0xadcdf7c8c50eb14aULL),
	F128_C(0x3fff1d4873168b9aULL, 0xa7805b8028990f08ULL),
	F128_C(0x3fff2387a6e75623ULL, 0x866c1fadb1c15cb6ULL),
	F128_C(0x3fff29e9df51fdeeULL, 0x12c25d15f5a24aa4ULL),
	F128_C(0x3fff306fe0a31b71ULL, 0x52de8d5a46305c86ULL),
	F128_C(0x3fff371a7373aa9cULL, 0xaa7145502f454798ULL),
	F128_C(0x3fff3dea64c12342ULL, 0x235b41223e13d774ULL),
	F128_C(0x3fff44e086061892ULL, 0xd03136f409df01a0ULL),
	F128_C(0x3fff4bfdad5362a2ULL, 0x71d4397afec42e21ULL),
	F128_C(0x3fff5342b569d4f8ULL, 0x1df0a83c49d86a64ULL),
	F128_C(0x3fff5ab07dd48542ULL, 0x958c93015191eb34ULL),
	F128_C(0x3fff6247eb03a558ULL, 0x4b1f0fa06fd2da43ULL),
	F128_C(0x3fff6a09e667f3bcULL, 0xc908b2fb1366ea95ULL),
	F128_C(0x3fff71f75e8ec5f7ULL, 0x3dd2370f2ef0acd7ULL),
	F128_C(0x3fff7a11473eb018ULL, 0x6d7d51023f6cda1fULL),
	F128_C(0x3fff82589994cce1ULL, 0x28acf88afab34a01ULL),
	F128_C(0x3fff8ace5422aa0dULL, 0xb5ba7c55a192c9bbULL),
	F128_C(0x3fff93737b0cdc5eULL, 0x4f4501c3f2540a23ULL),
	F128_C(0x3fff9c49182a3f09ULL, 0x01c7c46b071f2be6ULL),
	F128_C(0x3fffa5503b23e255ULL, 0xc8b424491caf87bdULL),
	F128_C(0x3fffae89f995ad3aULL, 0xd5e8734d1773205aULL),
	F128_C(0x3fffb7f76f2fb5e4ULL, 0x6eaa7b081ab53c53ULL),
	F128_C(0x3fffc199bdd85529ULL, 0xc2220cb12a091ba6ULL),
	F128_C(0x3fffcb720dcef906ULL, 0x91503cbd1e949db7ULL),
	F128_C(0x3fffd5818dcfba48ULL, 0x725da05aeb66e0ddULL),
	F128_C(0x3fffdfc97337b9b5ULL, 0xeb968cac39ed291bULL),
	F128_C(0x3fffea4afa2a490dULL, 0x9858f73a18f5db30ULL),
	F128_C(0x3ffff50765b6e454ULL, 0x0674f84b762862bbULL),
};

static const f128_u exp2_tbl_lo[32] = {
	F128_C(0x0000000000000000ULL, 0x0000000000000000ULL),
	F128_C(0x3f8b7fe53e3495f7ULL, 0xdf4baf84a05e2a0dULL),
	F128_C(0xbf8df26f5bafdd30ULL, 0xc53d757515ea64ebULL),
	F128_C(0xbf8b53a33b854e99ULL, 0x11a8bd8e8794f00aULL),
	F128_C(0x3f8de480d5427fdfULL, 0x5d61a4fc8f09af74ULL),
	F128_C(0xbf8d59d2f77e46e7ULL, 0xa64c3eb8a3798e48ULL),
	F128_C(0xbf8db13f35ea65bfULL, 0x482586c876fe1a85ULL),
	F128_C(0xbf8d0d5dbd4fdcb7ULL, 0xf0049fd7e5024e5aULL),
	F128_C(0xbf8b21343d8cbc9dULL, 0x60afd0e50e934682ULL),
	F128_C(0x3f8df8f84945afe7ULL, 0x1a66f90cbb4ecd85ULL),
	F128_C(0xbf89174d1f51f6efULL, 0x660eaeef034400c2ULL),
	F128_C(0xbf8d0ac312de3d92ULL, 0x1e9b8a8d2c2c336fULL),
	F128_C(0xbf8bfc9c45d1ea63ULL, 0xa8607d1b4ec6ceb0ULL),
	F128_C(0xbf8a6331ab837acfULL, 0xf49f6d7368d8777fULL),
	F128_C(0x3f8d76235f204a03ULL, 0x81a7ef6d8b2f8a0cULL),
	F128_C(0xbf8d138c54182337ULL, 0x6291d44341893b79ULL),
	F128_C(0x3f8df4f8eb7b05d4ULL, 0x49dd426768bd642cULL),
	F128_C(0xbf8ca5e5a54e930bULL, 0xaefa912cdd2876c1ULL),
	F128_C(0x3f8d7bd0ad9a5de5ULL, 0x814c7a086cd25f01ULL),
	F128_C(0x3f8aed5acb977581ULL, 0xea65a737bfbfb9cbULL),
	F128_C(0x3f8cf376b0f93999ULL, 0x8251a36c7686006eULL),
	F128_C(0xbf8c681da853f24eULL, 0x0be6c880b22fdc00ULL),
	F128_C(0xbf8dc89486bcf7a3ULL, 0x9e4dbd2ea21633a8ULL),
	F128_C(0xbf8dfebd6feb1fa3ULL, 0xf0420d402c4ce7e6ULL),
	F128_C(0x3f8dfef0eb99d7a9ULL, 0x102c58b5ae09d6d0ULL),
	F128_C(0x3f8d532240f0d5b9ULL, 0x2d896ab309d868eeULL),
	F128_C(0x3f8d9e51125928d9ULL, 0x98490010e5cce9f9ULL),
	F128_C(0x3f8d8765566b032dULL, 0xb74fb56677e6adb1ULL),
	F128_C(0xbf8d5829d82a98fdULL, 0xe240371f413970baULL),
	F128_C(0x3f8dc896a513bf56ULL, 0xed5492e49c943842ULL),
	F128_C(0x3f8bf86dea20610cULL, 0xeee13eb7bb006527ULL),
	F128_C(0xbf859bffc80ef2b5ULL, 0x17591dbdda6b205bULL),
};

static const f128_u log_tbl_hi[33] = {
	F128_C(0x0000000000000000ULL, 0x0000000000000000ULL),
	F128_C(0x3ff9f829b0e78330ULL, 0x04cf8fc13c7bc8a8ULL),
	F128_C(0x3ffaf0a30c01162aULL, 0x6617cc9716eeb32fULL),
	F128_C(0x3ffb6f0d28ae56b4ULL, 0xb9be499b9ed19b64ULL),
	F128_C(0x3ffbe27076e2af2eULL, 0x5e9ea87ffe1fe9e1ULL),
	F128_C(0x3ffc29552f81ff52ULL, 0x34c05dc7101f6fa7ULL),
	F128_C(0x3ffc5ff3070a793dULL, 0x3c873e20a072123cULL),
	F128_C(0x3ffc9525a9cf456bULL, 0x47641307538b8967ULL),
	F128_C(0x3ffcc8ff7c79a9a2ULL, 0x1ac25d81ef2ffb9aULL),
	F128_C(0x3ffcfb9186d5e3e2ULL, 0xa8d55466c3794d2dULL),
	F128_C(0x3ffd1675cababa60ULL, 0xe039cc7d57106e2eULL),
	F128_C(0x3ffd2e8e2bae11d3ULL, 0x09c2cc91a85081b4ULL),
	F128_C(0x3ffd4618bc21c5ecULL, 0x27d0b7b37b33c734ULL),
	F128_C(0x3ffd5d1bdbf5809cULL, 0xa508d8e0f71ff845ULL),
	F128_C(0x3ffd739d7f6bbd00ULL, 0x69ce24c53fad3ef8ULL),
	F128_C(0x3ffd89a3386c1425ULL, 0xab5a71881103c157ULL),
	F128_C(0x3ffd9f323ecbf984ULL, 0xbf2b68d766f40522ULL),
	F128_C(0x3ffdb44f77bcc8f6ULL, 0x28cbeedaae98e1e4ULL),
	F128_C(0x3ffdc8ff7c79a9a2ULL, 0x1ac25d81ef2ffb9aULL),
	F128_C(0x3ffddd46a04c1c4aULL, 0x0bee626a49d1db88ULL),
	F128_C(0x3ffdf128f5faf06eULL, 0xcb35c83b1131cf5dULL),
	F128_C(0x3ffe02552a5a5d0fULL, 0xec69c695d7ee7ffcULL),
	F128_C(0x3ffe0be72e4252a8ULL, 0x2b69897bb33dffcdULL),
	F128_C(0x3ffe154c3d2f4d5eULL, 0x9a98f33a3965e281ULL),
	F128_C(0x3ffe1e85f5e7040dULL, 0x03dec59a5f3e3c6cULL),
	F128_C(0x3ffe2795e1289b11ULL, 0xaeb783f3db968720ULL),
	F128_C(0x3ffe307d7334f10bULL, 0xe1fb590a1f566d9cULL),
	F128_C(0x3ffe393e0d3562a1ULL, 0x9a9c4426036df187ULL),
	F128_C(0x3ffe41d8fe84672aULL, 0xe6464bcc2f460178ULL),
	F128_C(0x3ffe4a4f85db03ebULL, 0xb0227bf47a6ec36cULL),
	F128_C(0x3ffe52a2d265bc5aULL, 0xaee77c8af15b2f5dULL),
	F128_C(0x3ffe5ad404c359f2ULL, 0xcfb29aaa5f0239a8ULL),
	F128_C(0x3ffe62e42fefa39eULL, 0xf35793c7673007e6ULL),
};

static const f128_u log_tbl_lo[33] = {
	F128_C(0x0000000000000000ULL, 0x0000000000000000ULL),
	F128_C(0xbf854544147acc88ULL, 0x3294b8824e29c072ULL),
	F128_C(0x3f8631a68e9a66ebULL, 0x6a4b2ce30a3e152eULL),
	F128_C(0x3f869ca183deca10ULL, 0xffbe47025e714069ULL),
	F128_C(0x3f89576e53af1005ULL, 0xfdbe55f74225f080ULL),
	F128_C(0xbf8adec086df1e10ULL, 0x3ac08a593f81bb24ULL),
	F128_C(0xbf8a406554719540ULL, 0x418339c7ea602525ULL),
	F128_C(0x3f8a899417da79eeULL, 0x2ecd28e27b5433dbULL),
	F128_C(0x3f892571d97a9d04ULL, 0x6b706c5c3c4cfd59ULL),
	F128_C(0xbf8a7db7f4f77549ULL, 0xba6fd09d34116553ULL),
	F128_C(0x3f881f833e82521eULL, 0x0cfa9a61e46e1ccbULL),
	F128_C(0xbf8a90910a5209bbULL, 0x21d5bd9661b3155aULL),
	F128_C(0x3f8b05772cd24c00ULL, 0xb44393cb5eeb55cbULL),
	F128_C(0x3f8b9f380b4a6b42ULL, 0x9a4bb094df9cbb76ULL),
	F128_C(0xbf8ba55221ef2315ULL, 0xa68a844436d87b2eULL),
	F128_C(0xbf8a800739afc97fULL, 0x5d4b9c15fc118c67ULL),
	F128_C(0x3f89819f483fecd1ULL, 0x51f5f0ace2b5e3b1ULL),
	F128_C(0xbf8b0dfac54b2f79ULL, 0xfc30eee5576df4edULL),
	F128_C(0x3f8a2571d97a9d04ULL, 0x6b706c5c3c4cfd59ULL),
	F128_C(0xbf8760af97b31945ULL, 0x0302a6daf00966a3ULL),
	F128_C(0x3f8bcf5649117429ULL, 0xec747b1ea5ce16baULL),
	F128_C(0x3f8ca3725c5c6261ULL, 0xa75dc4f512ac8e7fULL),
	F128_C(0x3f8bb64366fbbf35ULL, 0xd3ed11a90936f50cULL),
	F128_C(0xbf8c58962e67865fULL, 0x1870288ec900b570ULL),
	F128_C(0xbf8aa306b616fd12ULL, 0xd2a58c0cb69c7f35ULL),
	F128_C(0xbf88fe56c1467b5eULL, 0x622105c5e414cd31ULL),
	F128_C(0xbf8b1e7f48feccc7ULL, 0xee6456ebfbdf763aULL),
	F128_C(0x3f8aec42e2f93ce0ULL, 0x08264c083cf508a4ULL),
	F128_C(0xbf8cab1ddbc8aec5ULL, 0x4853345edc1fa3dfULL),
	F128_C(0x3f8c8b737b8c8ec5ULL, 0x7a3f3a22df8d3364ULL),
	F128_C(0x3f8c3df684907b52ULL, 0x61cd98f51c45b199ULL),
	F128_C(0x3f8a08b073c08af0ULL, 0x2c399eeeea76790bULL),
	F128_C(0xbf8a2a17e1979b31ULL, 0xace93a4ebe5d148fULL),
};

/* Evaluate exp(r) - 1 in double-quad for |r| <= 0.02 */
static dd128_u exp_poly_dd(dd128_u r)
{
	dd128_u p = dd128_from_q(f128_one(0));
	int i;

	for (i = 18; i >= 2; i--) {
		dd128_u t = __f128_dd_div(__f128_dd_mul(p, r),
			dd128_from_q(__f128_from_i64(i)));
		p = __f128_dd_add_q(t, f128_one(0));
	}
	return __f128_dd_mul(p, r);
}

/* Reduce x = (32*m + j)*(ln2/32) + r and return 2^(j/32) * exp(r) with *m_out = m */
static dd128_u exp_scaled_dd(dd128_u x, int32_t *m_out)
{
	f128_u kf = __f128_round(__f128_mul(x.hi, C_32_INV_LN2));
	int32_t k = (int32_t)__f128_to_double(kf);
	int j = k & 31;
	f128_u m1 = __f128_mul(kf, C_LN2_32_1);
	f128_u m2 = __f128_mul(kf, C_LN2_32_2);
	dd128_u p1 = { m1, __f128_fma(kf, C_LN2_32_1, f128_neg(m1)) };
	dd128_u p2 = { m2, __f128_fma(kf, C_LN2_32_2, f128_neg(m2)) };
	dd128_u r = __f128_dd_sub(x, p1);
	dd128_u pr, tbl;

	*m_out = (k - j) / 32;
	r = __f128_dd_sub(r, p2);
	r = __f128_dd_sub(r, dd128_from_q(__f128_mul(kf, C_LN2_32_3)));
	pr = __f128_dd_add_q(exp_poly_dd(r), f128_one(0));
	tbl = (dd128_u){ exp2_tbl_hi[j], exp2_tbl_lo[j] };
	return __f128_dd_mul(tbl, pr);
}

hidden f128_u __f128_exp_dd(dd128_u x)
{
	int32_t m;
	dd128_u v = exp_scaled_dd(x, &m);
	return __f128_ldexp(dd128_sum(v), (int)m);
}

hidden f128_u __f128_exp(f128_u a)
{
	if (f128_is_nan(a))
		return f128_canon_nan(a);
	if (f128_is_zero(a))
		return f128_one(0);
	if (f128_is_inf(a))
		return f128_sign(a) ? f128_zero(0) : a;
	if (__f128_gt(a, __f128_from_i64(F128_EXP_MAX_ARG)))
		return __f128_overflow(0);
	if (__f128_lt(a, __f128_from_i64(F128_EXP_MIN_ARG)))
		return __f128_underflow(f128_zero(0));
	return __f128_exp_dd(dd128_from_q(a));
}

static f128_u __f128_exp2(f128_u a)
{
	f128_u kf, frac;
	int32_t k, m;
	int j;
	dd128_u r, pr, tbl, v;

	if (f128_is_nan(a))
		return f128_canon_nan(a);
	if (f128_is_zero(a))
		return f128_one(0);
	if (f128_is_inf(a))
		return f128_sign(a) ? f128_zero(0) : a;
	if (__f128_ge(a, __f128_from_i64(F128_EXP2_MAX_ARG)))
		return __f128_overflow(0);
	if (__f128_lt(a, __f128_from_i64(F128_EXP2_MIN_ARG)))
		return __f128_underflow(f128_zero(0));

	if (__f128_is_int(a))
		return __f128_ldexp(f128_one(0), (int)__f128_to_double(a));

	kf = __f128_round(__f128_ldexp(a, 5));
	k = (int32_t)__f128_to_double(kf);
	j = k & 31;
	m = (k - j) / 32;
	frac = __f128_sub(a, __f128_ldexp(kf, -5));
	r = __f128_dd_mul_q((dd128_u){ F128_LN2_HI, F128_LN2_LO }, frac);
	pr = __f128_dd_add_q(exp_poly_dd(r), f128_one(0));
	tbl = (dd128_u){ exp2_tbl_hi[j], exp2_tbl_lo[j] };
	v = __f128_dd_mul(tbl, pr);
	return __f128_ldexp(dd128_sum(v), (int)m);
}

hidden f128_u __f128_expm1(f128_u a)
{
	int32_t m;
	dd128_u v;

	if (f128_is_nan(a))
		return f128_canon_nan(a);
	if (f128_is_zero(a))
		return a;
	if (f128_is_inf(a))
		return f128_sign(a) ? f128_one(1) : a;
	if (__f128_lt(f128_abs(a), __f128_ldexp(f128_one(0), -7)))
		return dd128_sum(exp_poly_dd(dd128_from_q(a)));
	if (__f128_lt(a, __f128_from_i64(-120)))
		return __f128_add(f128_one(1), __f128_ldexp(f128_one(0), -114));
	if (__f128_gt(a, __f128_from_i64(F128_EXP_MAX_ARG)))
		return __f128_overflow(0);

	v = exp_scaled_dd(dd128_from_q(a), &m);
	if (m >= -120 && m <= 120) {
		v = __f128_dd_sub(v, dd128_from_q(__f128_ldexp(f128_one(0), (int)(-m))));
		return __f128_ldexp(dd128_sum(v), (int)m);
	}
	return __f128_sub(__f128_ldexp(dd128_sum(v), (int)m), f128_one(0));
}

/* Evaluate log((1+u)/(1-u)) = 2 * (u + u^3/3 + ... + u^19/19) in double-quad */
static dd128_u log_u_series_dd(dd128_u u)
{
	dd128_u u2 = __f128_dd_mul(u, u);
	dd128_u one = dd128_from_q(f128_one(0));
	dd128_u s = { f128_zero(0), f128_zero(0) };
	int k;

	for (k = 19; k >= 1; k -= 2) {
		dd128_u invk = __f128_dd_div(one, dd128_from_q(__f128_from_i64(k)));
		s = __f128_dd_add(invk, __f128_dd_mul(s, u2));
	}
	return __f128_dd_mul_q(__f128_dd_mul(s, u), f128_two(0));
}

hidden dd128_u __f128_log_dd(f128_u a)
{
	int e, j;
	f128_u m, cj, d;
	dd128_u denom, u, series, tbl, kln2;

	m = __f128_frexp(a, &e);
	m = __f128_ldexp(m, 1);
	e--;

	j = (int)__f128_to_double(__f128_round(__f128_ldexp(__f128_sub(m, f128_one(0)), 5)));
	if (j < 0)
		j = 0;
	if (j > 32)
		j = 32;

	cj = __f128_ldexp(__f128_from_i64(32 + j), -5);
	d = __f128_sub(m, cj);
	denom = __f128_dd_add_q(dd128_from_q(m), cj);
	u = __f128_dd_div(dd128_from_q(d), denom);
	series = log_u_series_dd(u);
	tbl = (dd128_u){ log_tbl_hi[j], log_tbl_lo[j] };
	kln2 = __f128_dd_mul_q((dd128_u){ F128_LN2_HI, F128_LN2_LO }, __f128_from_i64(e));
	return __f128_dd_add(series, __f128_dd_add(tbl, kln2));
}

/* First-order Taylor refinement log(z.hi + z.lo) ~= log(z.hi) + z.lo / z.hi */
hidden dd128_u __f128_dd_log(dd128_u z)
{
	dd128_u r = __f128_log_dd(z.hi);
	if (!f128_is_zero(z.lo))
		r = __f128_dd_add_q(r, __f128_div(z.lo, z.hi));
	return r;
}

hidden f128_u __f128_log(f128_u a)
{
	if (f128_is_nan(a))
		return f128_canon_nan(a);
	if (f128_is_zero(a))
		return __f128_pole(1);
	if (f128_sign(a))
		return __f128_domain(a);
	if (f128_is_inf(a))
		return a;
	if (f128_is_pos_one(a))
		return f128_zero(0);
	return dd128_sum(__f128_log_dd(a));
}

static f128_u __f128_log2(f128_u a)
{
	dd128_u r;

	if (f128_is_nan(a))
		return f128_canon_nan(a);
	if (f128_is_zero(a))
		return __f128_pole(1);
	if (f128_sign(a))
		return __f128_domain(a);
	if (f128_is_inf(a))
		return a;
	if ((a.hi & F128_FRAC_HI) == 0 && a.lo == 0 && f128_exp(a) != 0)
		return __f128_from_i64(f128_exp(a) - F128_EXP_BIAS);
	r = __f128_dd_mul(__f128_log_dd(a), (dd128_u){ F128_INV_LN2_HI, F128_INV_LN2_LO });
	return dd128_sum(r);
}

static f128_u __f128_log10(f128_u a)
{
	dd128_u r;

	if (f128_is_nan(a))
		return f128_canon_nan(a);
	if (f128_is_zero(a))
		return __f128_pole(1);
	if (f128_sign(a))
		return __f128_domain(a);
	if (f128_is_inf(a))
		return a;
	if (f128_is_pos_one(a))
		return f128_zero(0);
	r = __f128_dd_mul(__f128_log_dd(a), (dd128_u){ F128_INV_LN10_HI, F128_INV_LN10_LO });
	return dd128_sum(r);
}

hidden f128_u __f128_log1p(f128_u a)
{
	f128_u minus1 = f128_one(1);

	if (f128_is_nan(a))
		return f128_canon_nan(a);
	if (f128_is_zero(a))
		return a;
	if (__f128_eq(a, minus1))
		return __f128_pole(1);
	if (__f128_lt(a, minus1))
		return __f128_domain(a);
	if (f128_is_inf(a))
		return a;
	if (__f128_le(f128_abs(a), __f128_ldexp(f128_one(0), -6))) {
		dd128_u denom = __f128_dd_add_q(dd128_from_q(f128_two(0)), a);
		dd128_u u = __f128_dd_div(dd128_from_q(a), denom);
		return dd128_sum(log_u_series_dd(u));
	}
	return dd128_sum(__f128_dd_log(__f128_dd_add_q(dd128_from_q(f128_one(0)), a)));
}

static f128_u __f128_pow(f128_u x, f128_u y)
{
	int sx, sy, sres = 0;
	dd128_u lnx, p;
	f128_u magx, r;

	if (f128_is_zero(y))
		return f128_is_snan(x) ? f128_canon_nan(x) : f128_one(0);
	if (__f128_eq(x, f128_one(0)) && !f128_is_snan(y))
		return f128_one(0);
	if (f128_is_nan(x) || f128_is_nan(y)) {
		if (f128_is_snan(x) || f128_is_snan(y))
			feraiseexcept(FE_INVALID);
		return f128_is_nan(x) ? f128_quiet_nan(x) : f128_quiet_nan(y);
	}

	sx = f128_sign(x);
	sy = f128_sign(y);
	magx = f128_abs(x);

	if (f128_is_inf(y)) {
		if (__f128_eq(magx, f128_one(0)))
			return f128_one(0);
		if (__f128_gt(magx, f128_one(0)))
			return sy ? f128_zero(0) : f128_inf(0);
		return sy ? f128_inf(0) : f128_zero(0);
	}
	if (f128_is_zero(x)) {
		int odd = __f128_is_odd_int(y);
		return sy ? __f128_pole(odd ? sx : 0) : f128_zero(odd ? sx : 0);
	}
	if (f128_is_inf(x)) {
		int odd = sx && __f128_is_odd_int(y);
		return sy ? f128_zero(odd) : f128_inf(odd);
	}
	if (sx) {
		if (!__f128_is_int(y))
			return __f128_domain(x);
		sres = __f128_is_odd_int(y);
	}
	if (__f128_eq(y, f128_one(0)))
		return x;
	if (__f128_eq(y, f128_two(0)))
		return __f128_mul(x, x);
	if (__f128_eq(y, f128_half(0)) && !sx)
		return __f128_sqrt(x);

	lnx = __f128_log_dd(magx);
	p = __f128_dd_mul_q(lnx, y);
	if (__f128_gt(p.hi, __f128_from_i64(F128_EXP_MAX_ARG)))
		return __f128_overflow(sres);
	if (__f128_lt(p.hi, __f128_from_i64(F128_EXP_MIN_ARG)))
		return __f128_underflow(f128_zero(sres));
	r = __f128_exp_dd(p);
	return sres ? f128_neg(r) : r;
}

hidden f128_u __f128_hypot(f128_u x, f128_u y)
{
	int32_t ex, ey, shift;
	f128_u sx, sy, s;

	if (f128_is_inf(x) || f128_is_inf(y)) {
		if (f128_is_snan(x) || f128_is_snan(y))
			feraiseexcept(FE_INVALID);
		return f128_inf(0);
	}
	if (f128_is_nan(x) || f128_is_nan(y)) {
		if (f128_is_snan(x) || f128_is_snan(y))
			feraiseexcept(FE_INVALID);
		return f128_is_nan(x) ? f128_quiet_nan(x) : f128_quiet_nan(y);
	}

	x = f128_abs(x);
	y = f128_abs(y);
	if (f128_is_zero(x))
		return y;
	if (f128_is_zero(y))
		return x;
	if (__f128_lt(x, y)) {
		f128_u t = x;
		x = y;
		y = t;
	}
	ex = f128_exp(x) - F128_EXP_BIAS;
	ey = f128_exp(y) - F128_EXP_BIAS;
	if (ex - ey > 120)
		return x;
	shift = -ex;
	sx = __f128_ldexp(x, shift);
	sy = __f128_ldexp(y, shift);
	s = __f128_sqrt(__f128_add(__f128_mul(sx, sx), __f128_mul(sy, sy)));
	s = __f128_ldexp(s, -shift);
	if (f128_is_inf(s))
		errno = ERANGE;
	return s;
}

static f128_u __f128_cbrt(f128_u x)
{
	int sx, e, rem, i;
	f128_u m, y, three;

	if (f128_is_nan(x))
		return f128_canon_nan(x);
	if (!f128_is_finite(x) || f128_is_zero(x))
		return x;

	sx = f128_sign(x);
	m = __f128_frexp(f128_abs(x), &e);
	/* Keep m in [0.5, 4.0) with exponent e divisible by 3 */
	rem = e % 3;
	if (rem < 0)
		rem += 3;
	m = __f128_ldexp(m, rem);
	e = (e - rem) / 3;

	/* Linear seed (~5 bits) + 6 Newton steps y <- (2*y + m/y^2)/3 (>113 bits) */
	y = __f128_from_double(0.65 + 0.25 * __f128_to_double(m));
	three = __f128_from_i64(3);
	for (i = 0; i < 6; i++) {
		f128_u y2 = __f128_mul(y, y);
		y = __f128_div(__f128_add(__f128_mul(f128_two(0), y), __f128_div(m, y2)), three);
	}
	y = __f128_ldexp(y, e);
	return sx ? f128_neg(y) : y;
}

f128_abi_t expf128(f128_abi_t x) { return f128_to_abi(__f128_exp(f128_from_abi(x))); }
f128_abi_t exp2f128(f128_abi_t x) { return f128_to_abi(__f128_exp2(f128_from_abi(x))); }
f128_abi_t expm1f128(f128_abi_t x) { return f128_to_abi(__f128_expm1(f128_from_abi(x))); }
f128_abi_t logf128(f128_abi_t x) { return f128_to_abi(__f128_log(f128_from_abi(x))); }
f128_abi_t log2f128(f128_abi_t x) { return f128_to_abi(__f128_log2(f128_from_abi(x))); }
f128_abi_t log10f128(f128_abi_t x) { return f128_to_abi(__f128_log10(f128_from_abi(x))); }
f128_abi_t log1pf128(f128_abi_t x) { return f128_to_abi(__f128_log1p(f128_from_abi(x))); }
f128_abi_t powf128(f128_abi_t x, f128_abi_t y) { return f128_to_abi(__f128_pow(f128_from_abi(x), f128_from_abi(y))); }
f128_abi_t hypotf128(f128_abi_t x, f128_abi_t y) { return f128_to_abi(__f128_hypot(f128_from_abi(x), f128_from_abi(y))); }
f128_abi_t cbrtf128(f128_abi_t x) { return f128_to_abi(__f128_cbrt(f128_from_abi(x))); }
