#include "f128_soft.h"

/*
 * Unsigned 128-bit and multi-word integer primitives implemented on pairs/arrays
 * of uint64_t so 32-bit targets without __int128 (e.g. i386) require zero
 * compiler runtime helper calls.
 */

static inline void u128_shl1(uint64_t *hi, uint64_t *lo)
{
	*hi = (*hi << 1) | (*lo >> 63);
	*lo <<= 1;
}

static inline void u128_shr1(uint64_t *hi, uint64_t *lo)
{
	*lo = (*lo >> 1) | (*hi << 63);
	*hi >>= 1;
}

static inline void u128_sub(uint64_t *hi, uint64_t *lo, uint64_t bhi, uint64_t blo)
{
	uint64_t rlo = *lo - blo;
	uint64_t borrow = *lo < blo;
	*lo = rlo;
	*hi = *hi - bhi - borrow;
}

static inline int u128_cmp(uint64_t ahi, uint64_t alo, uint64_t bhi, uint64_t blo)
{
	if (ahi != bhi)
		return ahi > bhi ? 1 : -1;
	if (alo != blo)
		return alo > blo ? 1 : -1;
	return 0;
}

/* Right-shift 192-bit (h:l:t) by k bits, accumulating any shifted-out 1s in *sticky */
static void shr192_sticky(uint64_t *h, uint64_t *l, uint64_t *t, int k, int *sticky)
{
	if (k <= 0)
		return;
	if (k >= 192) {
		if (*h || *l || *t)
			*sticky = 1;
		*h = 0;
		*l = 0;
		*t = 0;
		return;
	}
	while (k >= 64) {
		if (*t)
			*sticky = 1;
		*t = *l;
		*l = *h;
		*h = 0;
		k -= 64;
	}
	if (k > 0) {
		if ((*t << (64 - k)) != 0)
			*sticky = 1;
		*t = (*t >> k) | (*l << (64 - k));
		*l = (*l >> k) | (*h << (64 - k));
		*h >>= k;
	}
}

/*
 * Normalize a non-zero subnormal fraction (hi[47:0]:lo[63:0]) so the leading 1
 * lands at F128_IMPLICIT (hi bit 48 = bit 112 of the 128-bit pair), updating
 * *exp = 1 - shift_count.
 *
 * Note: bit 48 of uint64_t has 15 bits above it (63 - 48 = 15); when fh == 0,
 * shifting lo's MSB (at 63 - clz) up to bit 112 shifts left by (49 + clz) bits.
 */
static void norm_subnormal(uint64_t *hi, uint64_t *lo, int32_t *exp)
{
	const int top_pad = 63 - F128_HI_FRAC_BITS; /* 15 */
	uint64_t fh = *hi & F128_FRAC_HI;
	uint64_t fl = *lo;

	if (fh) {
		int s = __builtin_clzll(fh) - top_pad;
		*hi = (fh << s) | (fl >> (64 - s));
		*lo = fl << s;
		*exp = 1 - s;
	} else {
		int c = __builtin_clzll(fl);
		if (c <= top_pad) {
			int r = top_pad - c;
			*hi = fl >> r;
			*lo = r ? (fl << (64 - r)) : 0;
		} else {
			*hi = fl << (c - top_pad);
			*lo = 0;
		}
		*exp = 1 - (F128_HI_FRAC_BITS + 1 + c);
	}
}

static void unpack_norm(f128_u a, int *sign, int32_t *exp, uint64_t *hi, uint64_t *lo)
{
	*sign = f128_sign(a);
	*exp = f128_exp(a);
	*lo = a.lo;
	if (*exp == 0) {
		*hi = a.hi & F128_FRAC_HI;
		if (*hi || *lo)
			norm_subnormal(hi, lo, exp);
	} else {
		*hi = (a.hi & F128_FRAC_HI) | F128_IMPLICIT;
	}
}

hidden f128_u __f128_domain(f128_u a)
{
	if (f128_is_nan(a))
		return f128_canon_nan(a);
	feraiseexcept(FE_INVALID);
	errno = EDOM;
	return f128_nan(0);
}

hidden f128_u __f128_pole(int sign)
{
	feraiseexcept(FE_DIVBYZERO);
	errno = ERANGE;
	return f128_inf(sign);
}

hidden f128_u __f128_overflow(int sign)
{
	feraiseexcept(FE_OVERFLOW | FE_INEXACT);
	errno = ERANGE;
	return f128_inf(sign);
}

hidden f128_u __f128_underflow(f128_u x)
{
	feraiseexcept(FE_UNDERFLOW | FE_INEXACT);
	errno = ERANGE;
	return x;
}

static f128_u max_finite(int sign)
{
	return (f128_u){ ~UINT64_C(0), (sign ? F128_SIGN_BIT : 0) | F128_MAX_HI };
}

/* IEEE-754 rounding decision from dynamic rounding mode and GRS bits */
static inline int f128_should_round_up(int rmode, int sign, int lsb_odd,
	int guard, int sticky)
{
	int inexact = guard || sticky;
	switch (rmode) {
	case FE_UPWARD:
		return !sign && inexact;
	case FE_DOWNWARD:
		return sign && inexact;
	case FE_TOWARDZERO:
		return 0;
	case FE_TONEAREST:
	default:
		return guard && (sticky || lsb_odd);
	}
}

/*
 * Round and pack a normalized 113-bit significand (sh[48:0]:sl[63:0]) with
 * guard bit at tail[63] and remaining bits in tail[62:0] | sticky.
 */
static f128_u __f128_round_pack(int sign, int32_t exp, uint64_t sh, uint64_t sl,
	uint64_t tail, int sticky)
{
	int rmode, guard, rest, inexact;

	if (!sh && !sl && !tail && !sticky)
		return f128_zero(sign);

	if (exp <= 0) {
		shr192_sticky(&sh, &sl, &tail, 1 - exp, &sticky);
		exp = 0;
	}

	rmode = fegetround();
	guard = (int)(tail >> 63);
	rest = ((tail & ((UINT64_C(1) << 63) - 1)) != 0) || (sticky != 0);
	inexact = guard || rest;

	if (f128_should_round_up(rmode, sign, (int)(sl & 1), guard, rest)) {
		if (++sl == 0)
			++sh;
		if (exp == 0 && sh == F128_IMPLICIT) {
			exp = 1;
		} else if (sh >= F128_CARRY_BIT) {
			u128_shr1(&sh, &sl);
			exp++;
		}
	}

	if (exp >= F128_EXP_INF_NAN) {
		feraiseexcept(FE_OVERFLOW | FE_INEXACT);
		if (rmode == FE_TOWARDZERO || (rmode == FE_UPWARD && sign) ||
		    (rmode == FE_DOWNWARD && !sign))
			return max_finite(sign);
		return f128_inf(sign);
	}

	if (inexact)
		feraiseexcept(exp == 0 ? (FE_UNDERFLOW | FE_INEXACT) : FE_INEXACT);

	if (exp == 0 && !sh && !sl)
		return f128_zero(sign);

	return f128_pack_raw(sign, exp, sh, sl);
}

static f128_u propagate_nan2(f128_u a, f128_u b)
{
	if (f128_is_snan(a) || f128_is_snan(b))
		feraiseexcept(FE_INVALID);
	return f128_is_nan(a) ? f128_quiet_nan(a) : f128_quiet_nan(b);
}

hidden f128_u __f128_add(f128_u a, f128_u b)
{
	int sa, sb, sticky = 0;
	int32_t ea, eb, diff;
	uint64_t ah, al, bh, bl, bt = 0;

	if (f128_is_nan(a) || f128_is_nan(b))
		return propagate_nan2(a, b);

	sa = f128_sign(a);
	sb = f128_sign(b);

	if (f128_is_inf(a) || f128_is_inf(b)) {
		if (f128_is_inf(a) && f128_is_inf(b) && sa != sb) {
			feraiseexcept(FE_INVALID);
			return f128_nan(0);
		}
		return f128_is_inf(a) ? a : b;
	}

	if (f128_is_zero(a) && f128_is_zero(b))
		return sa == sb ? a : f128_zero(fegetround() == FE_DOWNWARD);
	if (f128_is_zero(a))
		return b;
	if (f128_is_zero(b))
		return a;

	/* Order by magnitude so |a| >= |b| */
	if (u128_cmp(a.hi & ~F128_SIGN_BIT, a.lo, b.hi & ~F128_SIGN_BIT, b.lo) < 0) {
		f128_u tmp = a;
		a = b;
		b = tmp;
	}

	unpack_norm(a, &sa, &ea, &ah, &al);
	unpack_norm(b, &sb, &eb, &bh, &bl);
	diff = ea - eb;

	if (diff > 0)
		shr192_sticky(&bh, &bl, &bt, diff, &sticky);

	if (sa == sb) {
		uint64_t rlo = al + bl;
		uint64_t carry = rlo < al;
		uint64_t rhi = ah + bh + carry;
		if (rhi >= F128_CARRY_BIT) {
			sticky |= (bt & 1) != 0;
			bt = (bt >> 1) | (rlo << 63);
			u128_shr1(&rhi, &rlo);
			ea++;
		}
		return __f128_round_pack(sa, ea, rhi, rlo, bt, sticky);
	} else {
		uint64_t rtail, rlo, rhi, borrow;
		if (sticky) {
			rtail = ~bt;
			borrow = 1;
		} else if (bt) {
			rtail = 0 - bt;
			borrow = 1;
		} else {
			rtail = 0;
			borrow = 0;
		}
		rlo = al - bl - borrow;
		borrow = (al < bl) || (borrow && (al - bl) == 0);
		rhi = ah - bh - borrow;

		if (!rhi && !rlo && !rtail && !sticky)
			return f128_zero(fegetround() == FE_DOWNWARD);

		while (rhi < F128_IMPLICIT) {
			rhi = (rhi << 1) | (rlo >> 63);
			rlo = (rlo << 1) | (rtail >> 63);
			rtail <<= 1;
			ea--;
		}
		return __f128_round_pack(sa, ea, rhi, rlo, rtail, sticky);
	}
}

hidden f128_u __f128_sub(f128_u a, f128_u b)
{
	return __f128_add(a, f128_neg(b));
}

/* 64x64 -> 128-bit unsigned product (uses 32x32 partial products on 32-bit targets) */
static void mul64_to_128(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo)
{
#ifdef __SIZEOF_INT128__
	__uint128_t p = (__uint128_t)a * b;
	*lo = (uint64_t)p;
	*hi = (uint64_t)(p >> 64);
#else
	uint32_t a0 = (uint32_t)a, a1 = (uint32_t)(a >> 32);
	uint32_t b0 = (uint32_t)b, b1 = (uint32_t)(b >> 32);
	uint64_t p00 = (uint64_t)a0 * b0;
	uint64_t p01 = (uint64_t)a0 * b1;
	uint64_t p10 = (uint64_t)a1 * b0;
	uint64_t p11 = (uint64_t)a1 * b1;
	uint64_t mid = (p00 >> 32) + (uint32_t)p01 + (uint32_t)p10;
	*lo = (p00 & 0xffffffffU) | (mid << 32);
	*hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
#endif
}

/* 128x128 -> 256-bit unsigned product p[0..3] (little-endian 64-bit words) */
static void u128_mul_128_to_256(uint64_t ah, uint64_t al, uint64_t bh, uint64_t bl,
	uint64_t p[4])
{
	uint64_t z0_hi, z0_lo, z1a_hi, z1a_lo, z1b_hi, z1b_lo, z2_hi, z2_lo;
	uint64_t t1, c1, t2, c2, carry, h1, hc1, h2, hc2, h3, hc3;

	mul64_to_128(al, bl, &z0_hi, &z0_lo);
	mul64_to_128(ah, bl, &z1a_hi, &z1a_lo);
	mul64_to_128(al, bh, &z1b_hi, &z1b_lo);
	mul64_to_128(ah, bh, &z2_hi, &z2_lo);

	p[0] = z0_lo;
	t1 = z0_hi + z1a_lo;
	c1 = (t1 < z0_hi);
	t2 = t1 + z1b_lo;
	c2 = (t2 < t1);
	p[1] = t2;
	carry = c1 + c2;

	h1 = z2_lo + z1a_hi;
	hc1 = (h1 < z2_lo);
	h2 = h1 + z1b_hi;
	hc2 = (h2 < h1);
	h3 = h2 + carry;
	hc3 = (h3 < h2);
	p[2] = h3;
	p[3] = z2_hi + hc1 + hc2 + hc3;
}

hidden f128_u __f128_mul(f128_u a, f128_u b)
{
	int sa, sb, sres, sticky = 0;
	int32_t ea, eb, eres;
	uint64_t ah, al, bh, bl, p[4], sh, sl, tail;

	if (f128_is_nan(a) || f128_is_nan(b))
		return propagate_nan2(a, b);

	sres = f128_sign(a) ^ f128_sign(b);

	if (f128_is_inf(a) || f128_is_inf(b)) {
		if (f128_is_zero(a) || f128_is_zero(b)) {
			feraiseexcept(FE_INVALID);
			return f128_nan(0);
		}
		return f128_inf(sres);
	}

	if (f128_is_zero(a) || f128_is_zero(b))
		return f128_zero(sres);

	unpack_norm(a, &sa, &ea, &ah, &al);
	unpack_norm(b, &sb, &eb, &bh, &bl);
	eres = ea + eb - F128_EXP_BIAS;

	u128_mul_128_to_256(ah, al, bh, bl, p);

	/*
	 * Each input significand has its leading 1 at bit 112, so their product lies
	 * in [2^224, 2^226), placing the leading 1 at bit 224 (p[3] bit 32) or bit
	 * 225 (p[3] bit 33). Shift left by 16 or 15 to place it at sh bit 48.
	 */
	if (p[3] & (UINT64_C(1) << 33)) {
		sh = (p[3] << 15) | (p[2] >> 49);
		sl = (p[2] << 15) | (p[1] >> 49);
		tail = (p[1] << 15) | (p[0] >> 49);
		sticky = (p[0] << 15) != 0;
		eres++;
	} else {
		sh = (p[3] << 16) | (p[2] >> 48);
		sl = (p[2] << 16) | (p[1] >> 48);
		tail = (p[1] << 16) | (p[0] >> 48);
		sticky = (p[0] << 16) != 0;
	}

	return __f128_round_pack(sres, eres, sh, sl, tail, sticky);
}

hidden f128_u __f128_div(f128_u a, f128_u b)
{
	int sa, sb, sres, i;
	int32_t ea, eb, eres;
	uint64_t ah, al, bh, bl, qh = 0, ql = 0, tail = 0;

	if (f128_is_nan(a) || f128_is_nan(b))
		return propagate_nan2(a, b);

	sres = f128_sign(a) ^ f128_sign(b);

	if (f128_is_inf(a)) {
		if (f128_is_inf(b)) {
			feraiseexcept(FE_INVALID);
			return f128_nan(0);
		}
		return f128_inf(sres);
	}
	if (f128_is_inf(b))
		return f128_zero(sres);
	if (f128_is_zero(b)) {
		if (f128_is_zero(a)) {
			feraiseexcept(FE_INVALID);
			return f128_nan(0);
		}
		feraiseexcept(FE_DIVBYZERO);
		return f128_inf(sres);
	}
	if (f128_is_zero(a))
		return f128_zero(sres);

	unpack_norm(a, &sa, &ea, &ah, &al);
	unpack_norm(b, &sb, &eb, &bh, &bl);
	eres = ea - eb + F128_EXP_BIAS;

	if (u128_cmp(ah, al, bh, bl) < 0) {
		u128_shl1(&ah, &al);
		eres--;
	}

	/* Restoring long division for 113 quotient bits + 1 guard bit */
	for (i = 0; i < F128_PREC_BITS + 1; i++) {
		int bit = 0;
		if (u128_cmp(ah, al, bh, bl) >= 0) {
			u128_sub(&ah, &al, bh, bl);
			bit = 1;
		}
		if (i <= F128_HI_FRAC_BITS) {
			qh = (qh << 1) | (uint64_t)bit;
		} else if (i < F128_PREC_BITS) {
			ql = (ql << 1) | (uint64_t)bit;
		} else {
			tail = bit ? (UINT64_C(1) << 63) : 0;
			break;
		}
		u128_shl1(&ah, &al);
	}

	return __f128_round_pack(sres, eres, qh, ql, tail, (ah | al) != 0);
}

/* 384-bit (6 x uint64_t, little-endian) wide accumulator helpers for exact FMA */
static void shr384_sticky(uint64_t w[6], int k, int *sticky)
{
	int ws, bs, i;
	if (k <= 0)
		return;
	if (k >= 384) {
		for (i = 0; i < 6; i++) {
			if (w[i])
				*sticky = 1;
			w[i] = 0;
		}
		return;
	}
	ws = k / 64;
	bs = k % 64;
	if (ws) {
		for (i = 0; i < ws; i++)
			if (w[i])
				*sticky = 1;
		for (i = 0; i < 6 - ws; i++)
			w[i] = w[i + ws];
		for (; i < 6; i++)
			w[i] = 0;
	}
	if (bs) {
		if ((w[0] << (64 - bs)) != 0)
			*sticky = 1;
		for (i = 0; i < 5; i++)
			w[i] = (w[i] >> bs) | (w[i + 1] << (64 - bs));
		w[5] >>= bs;
	}
}

static void add384(uint64_t a[6], const uint64_t b[6])
{
	uint64_t c = 0;
	int i;
	for (i = 0; i < 6; i++) {
		uint64_t t = a[i] + b[i];
		uint64_t c1 = (t < a[i]);
		uint64_t s = t + c;
		c = c1 + (s < t);
		a[i] = s;
	}
}

static void sub384_sticky(uint64_t a[6], const uint64_t b[6], int b_sticky)
{
	uint64_t borrow = b_sticky ? 1 : 0;
	int i;
	for (i = 0; i < 6; i++) {
		uint64_t ai = a[i];
		uint64_t bi = b[i];
		uint64_t t = ai - bi;
		uint64_t b1 = (ai < bi);
		uint64_t res = t - borrow;
		borrow = b1 + (t < borrow);
		a[i] = res;
	}
}

static int cmp384(const uint64_t a[6], const uint64_t b[6])
{
	int i;
	for (i = 5; i >= 0; i--) {
		if (a[i] != b[i])
			return a[i] > b[i] ? 1 : -1;
	}
	return 0;
}

hidden f128_u __f128_fma(f128_u a, f128_u b, f128_u c)
{
	int sa, sb, sc, sp, sres, sticky_p = 0, sticky_c = 0, sticky_res;
	int32_t ea, eb, ec, ep, eres;
	uint64_t ah, al, bh, bl, ch, cl, p[4];
	uint64_t pw[6] = {0}, cw[6] = {0};
	int i;

	if (f128_is_nan(a) || f128_is_nan(b) || f128_is_nan(c)) {
		if (f128_is_snan(a) || f128_is_snan(b) || f128_is_snan(c))
			feraiseexcept(FE_INVALID);
		if (f128_is_nan(a))
			return f128_quiet_nan(a);
		if (f128_is_nan(b))
			return f128_quiet_nan(b);
		return f128_quiet_nan(c);
	}

	sp = f128_sign(a) ^ f128_sign(b);

	if (f128_is_inf(a) || f128_is_inf(b)) {
		if (f128_is_zero(a) || f128_is_zero(b)) {
			feraiseexcept(FE_INVALID);
			return f128_nan(0);
		}
		if (f128_is_inf(c) && f128_sign(c) != sp) {
			feraiseexcept(FE_INVALID);
			return f128_nan(0);
		}
		return f128_inf(sp);
	}
	if (f128_is_inf(c))
		return c;

	if (f128_is_zero(a) || f128_is_zero(b)) {
		if (f128_is_zero(c))
			return sp == f128_sign(c) ? f128_zero(sp) : f128_zero(fegetround() == FE_DOWNWARD);
		return c;
	}

	unpack_norm(a, &sa, &ea, &ah, &al);
	unpack_norm(b, &sb, &eb, &bh, &bl);
	ep = ea + eb - F128_EXP_BIAS;
	u128_mul_128_to_256(ah, al, bh, bl, p);

	/*
	 * Place exact 226-bit product into 384-bit pw[5:0] with leading 1 at
	 * pw[4] bit 48 so pw[4]:pw[3] holds the 113-bit significand and pw[2:0]
	 * holds 192 guard/round/sticky bits before single-rounding.
	 */
	if (p[3] & (UINT64_C(1) << 33)) {
		pw[4] = (p[3] << 15) | (p[2] >> 49);
		pw[3] = (p[2] << 15) | (p[1] >> 49);
		pw[2] = (p[1] << 15) | (p[0] >> 49);
		pw[1] = p[0] << 15;
		ep++;
	} else {
		pw[4] = (p[3] << 16) | (p[2] >> 48);
		pw[3] = (p[2] << 16) | (p[1] >> 48);
		pw[2] = (p[1] << 16) | (p[0] >> 48);
		pw[1] = p[0] << 16;
	}

	if (f128_is_zero(c))
		return __f128_round_pack(sp, ep, pw[4], pw[3], pw[2], pw[1] != 0);

	unpack_norm(c, &sc, &ec, &ch, &cl);
	cw[4] = ch;
	cw[3] = cl;

	if (ep >= ec) {
		shr384_sticky(cw, ep - ec, &sticky_c);
		eres = ep;
	} else {
		shr384_sticky(pw, ec - ep, &sticky_p);
		eres = ec;
	}

	if (sp == sc) {
		add384(pw, cw);
		sres = sp;
		sticky_res = sticky_p | sticky_c;
	} else {
		int cmp = cmp384(pw, cw);
		if (cmp > 0 || (cmp == 0 && sticky_p >= sticky_c)) {
			if (cmp == 0 && sticky_p == sticky_c)
				return f128_zero(fegetround() == FE_DOWNWARD);
			sub384_sticky(pw, cw, sticky_c);
			sres = sp;
			sticky_res = sticky_p | sticky_c;
		} else {
			sub384_sticky(cw, pw, sticky_p);
			memcpy(pw, cw, sizeof pw);
			sres = sc;
			sticky_res = sticky_p | sticky_c;
		}
	}

	if (!pw[5] && !pw[4] && !pw[3] && !pw[2] && !pw[1] && !pw[0] && !sticky_res)
		return f128_zero(fegetround() == FE_DOWNWARD);

	while (pw[5] || pw[4] >= F128_CARRY_BIT) {
		shr384_sticky(pw, 1, &sticky_res);
		eres++;
	}
	while (pw[4] < F128_IMPLICIT) {
		for (i = 5; i > 0; i--)
			pw[i] = (pw[i] << 1) | (pw[i - 1] >> 63);
		pw[0] <<= 1;
		eres--;
	}

	sticky_res |= (pw[1] != 0 || pw[0] != 0);
	return __f128_round_pack(sres, eres, pw[4], pw[3], pw[2], sticky_res);
}

hidden f128_u __f128_sqrt(f128_u a)
{
	int sa, i;
	int32_t ea, eres;
	uint64_t ah, al, rh = 0, rl = 0, qh = 0, ql = 0, tail;

	if (f128_is_nan(a))
		return f128_canon_nan(a);
	if (f128_is_zero(a))
		return a;
	if (f128_sign(a))
		return __f128_domain(a);
	if (f128_is_inf(a))
		return a;

	unpack_norm(a, &sa, &ea, &ah, &al);
	ea -= F128_EXP_BIAS;
	if (ea & 1) {
		u128_shl1(&ah, &al);
		ea--;
	}
	eres = (ea >> 1) + F128_EXP_BIAS;

	/*
	 * Digit-by-digit binary square root: shift 2 radicand bits per step into
	 * remainder R and test R >= (4*Q + 1) to produce 113 significand + 1 guard bit.
	 */
	for (i = 0; i < F128_PREC_BITS + 1; i++) {
		uint64_t top2 = (ah >> F128_HI_FRAC_BITS) & 3;
		uint64_t th = (qh << 2) | (ql >> 62);
		uint64_t tl = (ql << 2) | 1;

		rh = (rh << 2) | (rl >> 62);
		rl = (rl << 2) | top2;
		ah = ((ah << 2) | (al >> 62)) & ((UINT64_C(1) << (F128_HI_FRAC_BITS + 2)) - 1);
		al <<= 2;

		u128_shl1(&qh, &ql);
		if (u128_cmp(rh, rl, th, tl) >= 0) {
			u128_sub(&rh, &rl, th, tl);
			ql |= 1;
		}
	}

	tail = (ql & 1) ? (UINT64_C(1) << 63) : 0;
	u128_shr1(&qh, &ql);
	return __f128_round_pack(0, eres, qh, ql, tail, (rh | rl) != 0);
}

static int __f128_cmp(f128_u a, f128_u b, int *unordered)
{
	int sa, sb, cmp;

	if (f128_is_nan(a) || f128_is_nan(b)) {
		if (unordered)
			*unordered = 1;
		return 0;
	}
	if (unordered)
		*unordered = 0;
	if (f128_is_zero(a) && f128_is_zero(b))
		return 0;
	sa = f128_sign(a);
	sb = f128_sign(b);
	if (sa != sb)
		return sa ? -1 : 1;
	cmp = u128_cmp(a.hi & ~F128_SIGN_BIT, a.lo, b.hi & ~F128_SIGN_BIT, b.lo);
	return sa ? -cmp : cmp;
}

hidden int __f128_eq(f128_u a, f128_u b) { int u; int c = __f128_cmp(a, b, &u); return !u && c == 0; }
hidden int __f128_lt(f128_u a, f128_u b) { int u; int c = __f128_cmp(a, b, &u); return !u && c < 0; }
hidden int __f128_le(f128_u a, f128_u b) { int u; int c = __f128_cmp(a, b, &u); return !u && c <= 0; }
hidden int __f128_gt(f128_u a, f128_u b) { int u; int c = __f128_cmp(a, b, &u); return !u && c > 0; }
hidden int __f128_ge(f128_u a, f128_u b) { int u; int c = __f128_cmp(a, b, &u); return !u && c >= 0; }

hidden f128_u __f128_from_u64(uint64_t v)
{
	int s;
	uint64_t sh, sl;

	if (v == 0)
		return f128_zero(0);
	s = 63 - __builtin_clzll(v);
	if (s <= F128_HI_FRAC_BITS) {
		sh = v << (F128_HI_FRAC_BITS - s);
		sl = 0;
	} else {
		int drop = s - F128_HI_FRAC_BITS;
		sh = v >> drop;
		sl = v << (64 - drop);
	}
	return f128_pack_raw(0, s + F128_EXP_BIAS, sh, sl);
}

hidden f128_u __f128_from_i64(int64_t v)
{
	uint64_t uv = v < 0 ? (uint64_t)(-(v + 1)) + 1 : (uint64_t)v;
	f128_u r = __f128_from_u64(uv);
	if (v < 0)
		r.hi |= F128_SIGN_BIT;
	return r;
}

#define F64_EXP_BIAS  1023
#define F64_EXP_MAX   0x7ff
#define F64_MANT_BITS 52
#define F64_FRAC_MASK ((UINT64_C(1) << F64_MANT_BITS) - 1)

hidden f128_u __f128_from_double(double d)
{
	uint64_t u, sign, exp, frac;

	memcpy(&u, &d, sizeof u);
	sign = (u >> 63) & 1;
	exp = (u >> F64_MANT_BITS) & F64_EXP_MAX;
	frac = u & F64_FRAC_MASK;

	if (exp == F64_EXP_MAX) {
		if (!frac)
			return f128_inf((int)sign);
		return (f128_u){ frac << 60, (sign << 63) | F128_NAN_HI | (frac >> 4) };
	}
	if (exp == 0) {
		int s;
		if (!frac)
			return f128_zero((int)sign);
		s = __builtin_clzll(frac) - (63 - F64_MANT_BITS);
		frac = (frac << s) & F64_FRAC_MASK;
		exp = (uint64_t)(F128_EXP_BIAS - (F64_EXP_BIAS - 1) - s);
	} else {
		exp = exp - F64_EXP_BIAS + F128_EXP_BIAS;
	}
	return f128_pack_raw((int)sign, (int)exp, frac >> 4, frac << 60);
}

hidden double __f128_to_double(f128_u a)
{
	int sa, sticky = 0, guard, rest;
	int32_t ea, ed;
	uint64_t ah, al, mant, tail, u;
	double d;

	if (f128_is_nan(a)) {
		u = ((uint64_t)f128_sign(a) << 63) | UINT64_C(0x7ff8000000000000);
		memcpy(&d, &u, sizeof d);
		return d;
	}
	if (f128_is_inf(a)) {
		u = ((uint64_t)f128_sign(a) << 63) | UINT64_C(0x7ff0000000000000);
		memcpy(&d, &u, sizeof d);
		return d;
	}
	if (f128_is_zero(a)) {
		u = (uint64_t)f128_sign(a) << 63;
		memcpy(&d, &u, sizeof d);
		return d;
	}

	unpack_norm(a, &sa, &ea, &ah, &al);
	ed = ea - F128_EXP_BIAS + F64_EXP_BIAS;

	/* Shift 113-bit significand right by 60 so leading 1 sits at mant bit 52 */
	mant = (ah << 4) | (al >> 60);
	tail = al << 4;
	if (ed <= 0) {
		int sh = 1 - ed;
		if (sh >= F64_MANT_BITS + 3) {
			sticky = 1;
			mant = 0;
			tail = 0;
		} else {
			sticky = (tail != 0) || ((mant << (64 - sh)) != 0);
			tail = sh ? (mant << (64 - sh)) : 0;
			mant >>= sh;
		}
		ed = 0;
	}

	guard = (int)(tail >> 63);
	rest = ((tail & ((UINT64_C(1) << 63) - 1)) != 0) || sticky;
	if (f128_should_round_up(fegetround(), sa, (int)(mant & 1), guard, rest)) {
		mant++;
		if (ed == 0 && mant == (UINT64_C(1) << F64_MANT_BITS)) {
			ed = 1;
		} else if (mant == (UINT64_C(1) << (F64_MANT_BITS + 1))) {
			mant >>= 1;
			ed++;
		}
	}

	if (ed >= F64_EXP_MAX)
		u = ((uint64_t)sa << 63) | UINT64_C(0x7ff0000000000000);
	else
		u = ((uint64_t)sa << 63) | ((uint64_t)ed << F64_MANT_BITS) | (mant & F64_FRAC_MASK);
	memcpy(&d, &u, sizeof d);
	return d;
}

hidden f128_u __f128_from_ld80(long double ld)
{
#if LDBL_MANT_DIG == 113
	f128_abi_t f;
	memcpy(&f, &ld, sizeof f);
	return f128_from_abi(f);
#elif LDBL_MANT_DIG == 53
	return __f128_from_double((double)ld);
#else
	union ldshape u = { ld };
	int sign = (u.i.se >> 15) & 1;
	int exp = u.i.se & F128_EXP_INF_NAN;
	uint64_t m = u.i.m;

	if (exp == F128_EXP_INF_NAN) {
		if (m == (UINT64_C(1) << 63))
			return f128_inf(sign);
		return f128_nan(sign);
	}
	if (exp == 0) {
		int clz;
		if (m == 0)
			return f128_zero(sign);
		clz = __builtin_clzll(m);
		m <<= clz;
		exp = 1 - clz;
	}
	return f128_pack_raw(sign, exp, (m & ~(UINT64_C(1) << 63)) >> 15, m << 49);
#endif
}

hidden long double __f128_to_ld80(f128_u a)
{
#if LDBL_MANT_DIG == 113
	f128_abi_t f = f128_to_abi(a);
	long double ld;
	memcpy(&ld, &f, sizeof ld);
	return ld;
#elif LDBL_MANT_DIG == 53
	return (long double)__f128_to_double(a);
#else
	union ldshape u = { 0 };
	int sa, sticky = 0, guard, rest;
	int32_t ea;
	uint64_t ah, al, m, tail;

	if (f128_is_nan(a)) {
		u.i.se = (uint16_t)((f128_sign(a) << 15) | F128_EXP_INF_NAN);
		u.i.m = UINT64_C(0xc000000000000000);
		return u.f;
	}
	if (f128_is_inf(a)) {
		u.i.se = (uint16_t)((f128_sign(a) << 15) | F128_EXP_INF_NAN);
		u.i.m = UINT64_C(0x8000000000000000);
		return u.f;
	}
	if (f128_is_zero(a)) {
		u.i.se = (uint16_t)(f128_sign(a) << 15);
		u.i.m = 0;
		return u.f;
	}

	unpack_norm(a, &sa, &ea, &ah, &al);
	m = (ah << 15) | (al >> 49);
	tail = al << 15;
	if (ea <= 0) {
		int sh = 1 - ea;
		if (sh >= 66) {
			sticky = 1;
			m = 0;
			tail = 0;
		} else {
			sticky = (tail != 0) || (sh < 64 && (m << (64 - sh)) != 0);
			if (sh < 64) {
				tail = sh ? (m << (64 - sh)) : tail;
				m >>= sh;
			} else {
				tail = (sh == 64) ? m : ((m >> (sh - 64)) << 63);
				m = 0;
			}
		}
		ea = 0;
	}

	guard = (int)(tail >> 63);
	rest = ((tail & ((UINT64_C(1) << 63) - 1)) != 0) || sticky;
	if (f128_should_round_up(fegetround(), sa, (int)(m & 1), guard, rest)) {
		if (++m == 0) {
			m = UINT64_C(1) << 63;
			ea++;
		} else if (ea == 0 && (m & (UINT64_C(1) << 63))) {
			ea = 1;
		}
	}
	if (ea >= F128_EXP_INF_NAN) {
		feraiseexcept(FE_OVERFLOW | FE_INEXACT);
		u.i.se = (uint16_t)((sa << 15) | F128_EXP_INF_NAN);
		u.i.m = UINT64_C(0x8000000000000000);
		return u.f;
	}
	if (guard || rest)
		feraiseexcept(ea == 0 ? (FE_UNDERFLOW | FE_INEXACT) : FE_INEXACT);
	u.i.se = (uint16_t)((sa << 15) | ea);
	u.i.m = m;
	return u.f;
#endif
}

static inline int round_int_away(int round_dir, int sign, int gt_half,
	int eq_half, int lsb_odd)
{
	switch (round_dir) {
	case FP_INT_UPWARD:
		return !sign;
	case FP_INT_DOWNWARD:
		return sign;
	case FP_INT_TONEARESTFROMZERO:
		return gt_half || eq_half;
	case FP_INT_TONEAREST:
		return gt_half || (eq_half && lsb_odd);
	case FP_INT_TOWARDZERO:
	default:
		return 0;
	}
}

/*
 * Round binary128 value to an integral floating-point value using explicit
 * direction round_dir (independent of dynamic fegetround() and silent on
 * FE_INEXACT; sets *inexact_out when non-NULL).
 */
hidden f128_u __f128_round_int(f128_u a, int round_dir, int *inexact_out)
{
	int sign = f128_sign(a);
	int bexp = f128_exp(a);
	int e, f, inexact = 0;

	if (bexp == F128_EXP_INF_NAN) {
		if (inexact_out)
			*inexact_out = 0;
		return f128_is_nan(a) ? f128_canon_nan(a) : a;
	}
	if (f128_is_zero(a)) {
		if (inexact_out)
			*inexact_out = 0;
		return a;
	}

	e = bexp - F128_EXP_BIAS;
	if (e >= F128_MANT_BITS) {
		if (inexact_out)
			*inexact_out = 0;
		return a;
	}

	if (e < 0) {
		int eq_half = (e == -1) && (((a.hi & F128_FRAC_HI) | a.lo) == 0);
		int gt_half = (e == -1) && !eq_half;
		if (inexact_out)
			*inexact_out = 1;
		return round_int_away(round_dir, sign, gt_half, eq_half, 0)
			? f128_one(sign) : f128_zero(sign);
	}

	/*
	 * 0 <= e < 112: low f = 112 - e bits are fractional. Because IEEE-754
	 * places biased exponent immediately above hi[47:0], incrementing the
	 * unit bit naturally carries out of an all-ones mantissa into bexp + 1.
	 */
	f = F128_MANT_BITS - e;
	if (f < 64) {
		uint64_t mask = (UINT64_C(1) << f) - 1;
		uint64_t frac = a.lo & mask;
		if (frac != 0) {
			uint64_t half = UINT64_C(1) << (f - 1);
			int gt_half = frac > half;
			int eq_half = frac == half;
			int lsb_odd = (a.lo & (UINT64_C(1) << f)) != 0;
			inexact = 1;
			a.lo &= ~mask;
			if (round_int_away(round_dir, sign, gt_half, eq_half, lsb_odd)) {
				uint64_t nlo = a.lo + (UINT64_C(1) << f);
				if (nlo < a.lo)
					a.hi++;
				a.lo = nlo;
			}
		}
	} else if (f == 64) {
		if (a.lo != 0) {
			uint64_t half = UINT64_C(1) << 63;
			int gt_half = a.lo > half;
			int eq_half = a.lo == half;
			int lsb_odd = (a.hi & 1) != 0;
			inexact = 1;
			a.lo = 0;
			if (round_int_away(round_dir, sign, gt_half, eq_half, lsb_odd))
				a.hi++;
		}
	} else {
		int fh = f - 64;
		uint64_t mask_hi = (UINT64_C(1) << fh) - 1;
		uint64_t frac_hi = a.hi & mask_hi;
		if (frac_hi != 0 || a.lo != 0) {
			uint64_t half_hi = UINT64_C(1) << (fh - 1);
			int gt_half = (frac_hi > half_hi) || (frac_hi == half_hi && a.lo != 0);
			int eq_half = (frac_hi == half_hi && a.lo == 0);
			/* When fh == 48 (e == 0, |a| in [1, 2)), the integer part is 1 (odd) */
			int lsb_odd = (fh == F128_HI_FRAC_BITS) ? 1
				: ((a.hi & (UINT64_C(1) << fh)) != 0);
			inexact = 1;
			a.hi &= ~mask_hi;
			a.lo = 0;
			if (round_int_away(round_dir, sign, gt_half, eq_half, lsb_odd))
				a.hi += UINT64_C(1) << fh;
		}
	}

	if (inexact_out)
		*inexact_out = inexact;
	return a;
}

hidden f128_u __f128_trunc(f128_u a)
{
	return __f128_round_int(a, FP_INT_TOWARDZERO, 0);
}

hidden f128_u __f128_floor(f128_u a)
{
	return __f128_round_int(a, FP_INT_DOWNWARD, 0);
}

hidden f128_u __f128_ceil(f128_u a)
{
	return __f128_round_int(a, FP_INT_UPWARD, 0);
}

hidden f128_u __f128_round(f128_u a)
{
	return __f128_round_int(a, FP_INT_TONEARESTFROMZERO, 0);
}

hidden f128_u __f128_roundeven(f128_u a)
{
	return __f128_round_int(a, FP_INT_TONEAREST, 0);
}

hidden f128_u __f128_frexp(f128_u a, int *eptr)
{
	int sa;
	int32_t ea;
	uint64_t ah, al;

	if (!f128_is_finite(a) || f128_is_zero(a)) {
		*eptr = 0;
		return f128_is_nan(a) ? f128_canon_nan(a) : a;
	}
	unpack_norm(a, &sa, &ea, &ah, &al);
	*eptr = (int)(ea - F128_EXP_BIAS + 1);
	return f128_pack_raw(sa, F128_EXP_BIAS - 1, ah, al);
}

hidden f128_u __f128_ldexp(f128_u a, int n)
{
	int sa;
	int32_t ea;
	int64_t eres;
	uint64_t ah, al;
	f128_u r;

	if (!f128_is_finite(a))
		return f128_is_nan(a) ? f128_canon_nan(a) : a;
	if (f128_is_zero(a) || n == 0)
		return a;

	unpack_norm(a, &sa, &ea, &ah, &al);
	eres = (int64_t)ea + n;
	if (eres >= F128_EXP_INF_NAN) {
		r = __f128_round_pack(sa, F128_EXP_INF_NAN, ah, al, 0, 0);
		errno = ERANGE;
		return r;
	}
	if (eres < -200) {
		r = __f128_round_pack(sa, -200, ah, al, 0, 0);
		errno = ERANGE;
		return r;
	}
	r = __f128_round_pack(sa, (int32_t)eres, ah, al, 0, 0);
	if (f128_exp(r) == 0 && (f128_is_zero(r) || eres <= 0))
		errno = ERANGE;
	return r;
}

hidden f128_u __f128_modf(f128_u a, f128_u *iptr)
{
	int exp = f128_exp(a), sa = f128_sign(a);
	f128_u t;

	if (f128_is_nan(a)) {
		f128_u q = f128_canon_nan(a);
		*iptr = q;
		return q;
	}
	if (f128_is_inf(a)) {
		*iptr = a;
		return f128_zero(sa);
	}
	if (exp - F128_EXP_BIAS >= F128_MANT_BITS) {
		*iptr = a;
		return f128_zero(sa);
	}
	t = __f128_trunc(a);
	*iptr = t;
	return f128_copysign(__f128_sub(a, t), a);
}

hidden f128_u __f128_fmod(f128_u a, f128_u b)
{
	int sa, sb;
	int32_t ea, eb, n;
	uint64_t ah, al, bh, bl;

	if (f128_is_nan(a) || f128_is_nan(b))
		return propagate_nan2(a, b);
	if (f128_is_inf(a) || f128_is_zero(b))
		return __f128_domain(f128_zero(0));
	if (f128_is_zero(a) || f128_is_inf(b))
		return a;

	sa = f128_sign(a);
	if (u128_cmp(a.hi & ~F128_SIGN_BIT, a.lo, b.hi & ~F128_SIGN_BIT, b.lo) < 0)
		return a;

	unpack_norm(a, &sa, &ea, &ah, &al);
	unpack_norm(b, &sb, &eb, &bh, &bl);
	n = ea - eb;

	while (n--) {
		if (u128_cmp(ah, al, bh, bl) >= 0)
			u128_sub(&ah, &al, bh, bl);
		if (!ah && !al)
			return f128_zero(sa);
		u128_shl1(&ah, &al);
	}
	if (u128_cmp(ah, al, bh, bl) >= 0)
		u128_sub(&ah, &al, bh, bl);
	if (!ah && !al)
		return f128_zero(sa);

	while (ah < F128_IMPLICIT) {
		u128_shl1(&ah, &al);
		eb--;
	}
	return __f128_round_pack(sa, eb, ah, al, 0, 0);
}

hidden int __f128_is_int(f128_u a)
{
	f128_u t;
	if (!f128_is_finite(a))
		return 0;
	t = __f128_trunc(a);
	return t.hi == a.hi && t.lo == a.lo;
}

hidden int __f128_is_odd_int(f128_u a)
{
	int32_t e;
	if (!__f128_is_int(a) || f128_is_zero(a))
		return 0;
	e = f128_exp(a) - F128_EXP_BIAS;
	if (e == 0)
		return 1;
	if (e >= F128_PREC_BITS)
		return 0;
	if (e <= F128_HI_FRAC_BITS)
		return (int)((a.hi >> (F128_HI_FRAC_BITS - e)) & 1);
	return (int)((a.lo >> (F128_MANT_BITS - e)) & 1);
}

/*
 * Compensated double-quad (~226-bit) arithmetic using Knuth TwoSum,
 * Dekker QuickTwoSum (requires |a| >= |b|), and FMA-based TwoProd.
 */
static inline dd128_u dd_two_sum(f128_u a, f128_u b)
{
	f128_u s = __f128_add(a, b);
	f128_u v = __f128_sub(s, a);
	f128_u e = __f128_add(__f128_sub(a, __f128_sub(s, v)), __f128_sub(b, v));
	return (dd128_u){ s, e };
}

static inline dd128_u dd_quick_two_sum(f128_u a, f128_u b)
{
	f128_u s = __f128_add(a, b);
	f128_u e = __f128_sub(b, __f128_sub(s, a));
	return (dd128_u){ s, e };
}

static inline dd128_u dd_two_prod(f128_u a, f128_u b)
{
	f128_u p = __f128_mul(a, b);
	f128_u e = __f128_fma(a, b, f128_neg(p));
	return (dd128_u){ p, e };
}

hidden dd128_u __f128_dd_add(dd128_u a, dd128_u b)
{
	dd128_u s = dd_two_sum(a.hi, b.hi);
	dd128_u t = dd_two_sum(a.lo, b.lo);
	s.lo = __f128_add(s.lo, t.hi);
	s = dd_quick_two_sum(s.hi, s.lo);
	s.lo = __f128_add(s.lo, t.lo);
	return dd_quick_two_sum(s.hi, s.lo);
}

hidden dd128_u __f128_dd_sub(dd128_u a, dd128_u b)
{
	return __f128_dd_add(a, dd128_neg(b));
}

hidden dd128_u __f128_dd_mul(dd128_u a, dd128_u b)
{
	dd128_u p = dd_two_prod(a.hi, b.hi);
	p.lo = __f128_add(p.lo, __f128_add(__f128_mul(a.hi, b.lo), __f128_mul(a.lo, b.hi)));
	return dd_quick_two_sum(p.hi, p.lo);
}

hidden dd128_u __f128_dd_div(dd128_u a, dd128_u b)
{
	f128_u q1 = __f128_div(a.hi, b.hi);
	dd128_u r = __f128_dd_sub(a, __f128_dd_mul_q(b, q1));
	f128_u q2 = __f128_div(r.hi, b.hi);
	r = __f128_dd_sub(r, __f128_dd_mul_q(b, q2));
	f128_u q3 = __f128_div(r.hi, b.hi);
	dd128_u s = dd_quick_two_sum(q1, q2);
	return dd_quick_two_sum(s.hi, __f128_add(s.lo, q3));
}

hidden dd128_u __f128_dd_add_q(dd128_u a, f128_u b)
{
	return __f128_dd_add(a, dd128_from_q(b));
}

hidden dd128_u __f128_dd_mul_q(dd128_u a, f128_u b)
{
	return __f128_dd_mul(a, dd128_from_q(b));
}

/*
 * Trigonometric range reduction a = n * (pi/2) + (rhi + rlo) with |r| <= pi/4:
 *   - |a| <= pi/4  : identity (n = 0).
 *   - |a| < 2^28   : 3-term Cody-Waite subtraction using 339-bit pi/2 split
 *                    (F128_PIO2_1 + F128_PIO2_2 + F128_PIO2_3) with exact FMA.
 *   - |a| >= 2^28  : Payne-Hanek reduction via __rem_pio2_large on five 24-bit
 *                    chunks covering all 113 significand bits of a.
 */
hidden int __f128_rem_pio2(f128_u a, f128_u *rhi, f128_u *rlo)
{
	int sa = f128_sign(a);
	f128_u x = f128_abs(a);
	int32_t ex = f128_exp(x) - F128_EXP_BIAS;

	if (ex < -1 || (ex == -1 && __f128_le(x, F128_PI_4_HI))) {
		*rhi = a;
		*rlo = f128_zero(sa);
		return 0;
	}

	if (ex < 28) {
		const f128_u inv_pio2 = F128_C(0x3ffe45f306dc9c88ULL, 0x2a53f84eafa3ea6aULL); /* 2/pi */
		f128_u n_f = __f128_round(__f128_mul(x, inv_pio2));
		int32_t n = (int32_t)__f128_to_double(n_f);
		dd128_u r = dd128_from_q(x);

		r = __f128_dd_sub(r, dd_two_prod(n_f, F128_PIO2_1));
		r = __f128_dd_sub(r, dd_two_prod(n_f, F128_PIO2_2));
		r = __f128_dd_sub(r, dd128_from_q(__f128_mul(n_f, F128_PIO2_3)));

		if (sa) {
			r = dd128_neg(r);
			n = -n;
		}
		*rhi = r.hi;
		*rlo = r.lo;
		return n;
	}

	{
		double tx[5], ty[3];
		int32_t e0 = ex - 23;
		int nx = 0, i, n;
		f128_u z = __f128_ldexp(x, 23 - ex);
		dd128_u r;

		for (i = 0; i < 5; i++) {
			f128_u tr = __f128_trunc(z);
			tx[i] = __f128_to_double(tr);
			if (tx[i] != 0.0)
				nx = i + 1;
			z = __f128_ldexp(__f128_sub(z, tr), 24);
		}
		if (nx == 0)
			nx = 1;
		n = __rem_pio2_large(tx, ty, (int)e0, nx, 3);
		r = dd_two_sum(__f128_from_double(ty[0]), __f128_from_double(ty[1]));
		r = __f128_dd_add_q(r, __f128_from_double(ty[2]));
		if (sa) {
			r = dd128_neg(r);
			n = -n;
		}
		*rhi = r.hi;
		*rlo = r.lo;
		return n;
	}
}
