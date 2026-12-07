#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include "float128_impl.h"

/*
 * Exact decimal and hexadecimal string-to-_Float128 conversion.
 *
 * Decimal multiprecision scaling invariant:
 *   Significant decimal digits are packed into a circular array x[0..KMAX-1]
 *   of 9-digit base-10^9 limbs with virtual radix point `rp` digits to the
 *   right of x[a]'s top digit. After aligning rp to a multiple of 9, we scale
 *   x[a..z) by powers of two (<< 29 when below 2^112, >> 9 or >> 1 when above
 *   2^113 - 1) while adjusting binary exponent e2 oppositely until rp == 36
 *   (4 limbs = B1B_DIG) and the 4 integer limbs lie in [2^112, 2^113 - 1].
 *
 *   2^113 - 1 = 10,384,593,717,069,655,257,060,992,658,440,191, which splits
 *   into the 4 base-10^9 limbs `f128_th` below. Once scaled into that window,
 *   packing the top 4 limbs yields the normalized 113-bit significand directly,
 *   and x[a + 4 .. z) gives the exact fractional remainder for IEEE rounding.
 */

#define B1B_DIG 4
#define KMAX    2048
#define MASK    (KMAX - 1)

static const uint32_t f128_th[B1B_DIG] = {
	10384593U, 717069655U, 257060992U, 658440191U
};

static _Float128 round_pack_f128(int sign, long long exp, uint64_t m_hi,
	uint64_t m_lo, int half_cmp, int rem_nonzero)
{
	int rmode = fegetround();

	if (exp > F128_MAX_EXP) {
		errno = ERANGE;
		return f128_overflow_val(rmode, sign);
	}

	if (exp >= F128_MIN_NORMAL_EXP) {
		if (f128_round_up(rmode, sign, (int)(m_lo & 1), half_cmp, rem_nonzero)) {
			if (++m_lo == 0)
				++m_hi;
			if (m_hi >= F128_CARRY_BIT) {
				m_lo = (m_lo >> 1) | (m_hi << 63);
				m_hi >>= 1;
				exp++;
			}
		}
		if (exp > F128_MAX_EXP) {
			errno = ERANGE;
			return f128_overflow_val(rmode, sign);
		}
		return f128_pack((sign ? F128_SIGN_BIT : 0) |
			((uint64_t)(exp + F128_EXP_BIAS) << F128_HI_FRAC_BITS) |
			(m_hi & F128_FRAC_HI), m_lo);
	}

	/* Subnormal or complete underflow: shift right by (-16382 - exp) bits */
	long long shift = F128_MIN_NORMAL_EXP - exp;
	int sub_half_cmp = -1;
	int sub_nonzero = 1;

	if (shift >= F128_MANT_DIG + 1) {
		m_hi = 0;
		m_lo = 0;
	} else if (shift == F128_MANT_DIG) {
		/* Implicit bit (bit 112) becomes the 0.5-ULP guard bit */
		int sticky = ((m_hi & F128_FRAC_HI) != 0) || (m_lo != 0) || rem_nonzero;
		sub_half_cmp = sticky ? 1 : 0;
		m_hi = 0;
		m_lo = 0;
	} else {
		int s = (int)shift;
		int guard, sticky;
		if (s <= 64) {
			guard = (s == 64) ? (int)(m_lo >> 63) : (int)((m_lo >> (s - 1)) & 1);
			uint64_t mask = (s == 1) ? 0
				: ((s == 64) ? ((UINT64_C(1) << 63) - 1)
				: ((UINT64_C(1) << (s - 1)) - 1));
			sticky = ((m_lo & mask) != 0) || rem_nonzero;
			if (s == 64) {
				m_lo = m_hi;
				m_hi = 0;
			} else {
				m_lo = (m_lo >> s) | (m_hi << (64 - s));
				m_hi >>= s;
			}
		} else {
			int s2 = s - 64;
			guard = (int)((m_hi >> (s2 - 1)) & 1);
			uint64_t mask = (s2 == 1) ? 0 : ((UINT64_C(1) << (s2 - 1)) - 1);
			sticky = ((m_hi & mask) != 0) || (m_lo != 0) || rem_nonzero;
			m_lo = m_hi >> s2;
			m_hi = 0;
		}
		sub_nonzero = guard || sticky;
		sub_half_cmp = !guard ? -1 : (sticky ? 1 : 0);
	}

	if (f128_round_up(rmode, sign, (int)(m_lo & 1), sub_half_cmp, sub_nonzero)) {
		if (++m_lo == 0)
			++m_hi;
	}

	if (sub_nonzero || (m_hi == 0 && m_lo == 0))
		errno = ERANGE;

	return f128_pack((sign ? F128_SIGN_BIT : 0) | m_hi, m_lo);
}

/* (hi:lo) = (hi:lo) * 10^9 + add using 32-bit halves so 32-bit targets need no __int128 */
static void u128_mul1e9_add(uint64_t *hi, uint64_t *lo, uint32_t add)
{
	uint64_t lo0 = *lo & 0xffffffffULL;
	uint64_t lo1 = *lo >> 32;
	uint64_t t0 = lo0 * DEC_RADIX + add;
	uint64_t t1 = lo1 * DEC_RADIX + (t0 >> 32);
	*lo = (t0 & 0xffffffffULL) | (t1 << 32);
	*hi = *hi * DEC_RADIX + (t1 >> 32);
}

static long long scan_exp_str(const char **sp)
{
	const char *p = *sp;
	int neg = 0;
	long long y = 0;

	if (*p == '+' || *p == '-') {
		neg = (*p == '-');
		p++;
	}
	if ((unsigned)(*p - '0') >= 10U)
		return LLONG_MIN;

	for (; (unsigned)(*p - '0') < 10U; p++) {
		if (y < (long long)DEC_RADIX)
			y = 10 * y + (*p - '0');
	}
	*sp = p;
	return neg ? -y : y;
}

static int match_dp(const char *s, const char *dp, size_t dplen)
{
	return dplen == 1 ? (*s == dp[0]) : (strncmp(s, dp, dplen) == 0);
}

static _Float128 parse_hex_f128(const char **sp, int sign,
	const char *dp, size_t dplen)
{
	const char *p = *sp;
	uint64_t m_hi = 0, m_lo = 0;
	int extra_nonzero = 0;
	int gotdig = 0, gotrad = 0;
	long long rp = 0, dc = 0, dc_kept = 0, e2_exp = 0;

	while (*p == '0') {
		gotdig = 1;
		p++;
	}

	if (match_dp(p, dp, dplen)) {
		gotrad = 1;
		p += dplen;
		while (*p == '0') {
			gotdig = 1;
			rp--;
			p++;
		}
	}

	/* Keep up to 30 significant hex nibbles (120 bits > 113-bit precision) */
	for (;;) {
		unsigned int ch = (unsigned char)*p;
		int d;
		if (ch - '0' < 10U) {
			d = (int)(ch - '0');
		} else if ((ch | 32U) - 'a' < 6U) {
			d = (int)((ch | 32U) - 'a' + 10U);
		} else if (!gotrad && match_dp(p, dp, dplen)) {
			gotrad = 1;
			rp = dc;
			p += dplen;
			continue;
		} else {
			break;
		}
		gotdig = 1;
		if (dc_kept < 30) {
			m_hi = (m_hi << 4) | (m_lo >> 60);
			m_lo = (m_lo << 4) | (unsigned)d;
			dc_kept++;
		} else if (d) {
			extra_nonzero = 1;
		}
		dc++;
		p++;
	}

	if (!gotdig) {
		/* Caller backtracks before 'x' so leading "0" is consumed */
		return f128_zero(sign);
	}
	*sp = p;
	if (!gotrad)
		rp = dc;

	if ((*p | 32) == 'p') {
		const char *ep = p + 1;
		long long ex = scan_exp_str(&ep);
		if (ex != LLONG_MIN) {
			e2_exp = ex;
			*sp = ep;
		}
	}

	if (m_hi == 0 && m_lo == 0)
		return f128_zero(sign);

	long long e2 = 4 * (rp - dc_kept) + e2_exp;
	if (e2 > 20000) {
		errno = ERANGE;
		return f128_overflow_val(fegetround(), sign);
	}
	if (e2 < -20000) {
		int up = f128_round_up(fegetround(), sign, 0, -1, 1);
		errno = ERANGE;
		return f128_pack(sign ? F128_SIGN_BIT : 0, up ? 1 : 0);
	}

	int guard = 0, sticky = extra_nonzero;
	while (m_hi >= F128_CARRY_BIT) {
		if (guard)
			sticky = 1;
		guard = (int)(m_lo & 1);
		m_lo = (m_lo >> 1) | (m_hi << 63);
		m_hi >>= 1;
		e2++;
	}
	while (!(m_hi & F128_IMPLICIT)) {
		m_hi = (m_hi << 1) | (m_lo >> 63);
		m_lo <<= 1;
		e2--;
	}

	int rem_nonzero = guard || sticky;
	int rem_half_cmp = !guard ? -1 : (sticky ? 1 : 0);
	return round_pack_f128(sign, e2 + F128_MANT_BITS, m_hi, m_lo,
		rem_half_cmp, rem_nonzero);
}

static _Float128 parse_dec_f128(const char **sp, int sign,
	const char *dp, size_t dplen, int *converted)
{
	static const uint32_t p10s[] = {
		10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000
	};
	const char *p = *sp;
	uint32_t x[KMAX];
	int j = 0, k = 0, a, z, i;
	long long lrp = 0, dc = 0, e10 = 0;
	int gotdig = 0, gotrad = 0, e2 = 0;

	while (*p == '0') {
		gotdig = 1;
		p++;
	}
	if (match_dp(p, dp, dplen)) {
		gotrad = 1;
		p += dplen;
		while (*p == '0') {
			gotdig = 1;
			lrp--;
			p++;
		}
	}

	x[0] = 0;
	for (;;) {
		unsigned int ch = (unsigned char)*p;
		if (ch - '0' < 10U) {
			if (k < KMAX - 4) {
				x[k] = j ? (x[k] * 10U + (uint32_t)(ch - '0'))
					: (uint32_t)(ch - '0');
				if (++j == DEC_LIMB_DIGITS) {
					k++;
					j = 0;
				}
			} else if (ch != '0') {
				x[KMAX - 4] |= 1U;
			}
			dc++;
			gotdig = 1;
			p++;
		} else if (!gotrad && match_dp(p, dp, dplen)) {
			gotrad = 1;
			lrp = dc;
			p += dplen;
		} else {
			break;
		}
	}

	if (!gotdig) {
		*converted = 0;
		return f128_zero(0);
	}
	*converted = 1;
	*sp = p;
	if (!gotrad)
		lrp = dc;

	if ((*p | 32) == 'e') {
		const char *ep = p + 1;
		e10 = scan_exp_str(&ep);
		if (e10 != LLONG_MIN) {
			*sp = ep;
			lrp += e10;
		}
	}

	if (!x[0])
		return f128_zero(sign);

	if (lrp > 5000) {
		errno = ERANGE;
		return f128_overflow_val(fegetround(), sign);
	}
	if (lrp < -5050) {
		int up = f128_round_up(fegetround(), sign, 0, -1, 1);
		errno = ERANGE;
		return f128_pack(sign ? F128_SIGN_BIT : 0, up ? 1 : 0);
	}

	/* Pad final partial 9-digit limb with trailing zeros */
	if (j) {
		for (; j < DEC_LIMB_DIGITS; j++)
			x[k] *= 10;
		k++;
	}

	a = 0;
	z = k;
	long long rp = lrp;

	while (z > a && !x[z - 1])
		z--;

	/* Align decimal radix point `rp` to limb boundary (multiple of 9 digits) */
	if (rp % DEC_LIMB_DIGITS) {
		int rpm9 = rp >= 0 ? (int)(rp % DEC_LIMB_DIGITS)
			: (int)(rp % DEC_LIMB_DIGITS) + DEC_LIMB_DIGITS;
		uint32_t p10 = p10s[DEC_LIMB_DIGITS - 1 - rpm9];
		uint32_t carry = 0;
		for (k = a; k != z; k++) {
			uint32_t tmp = x[k] % p10;
			x[k] = x[k] / p10 + carry;
			carry = (DEC_RADIX / p10) * tmp;
			if (k == a && !x[k]) {
				a = (a + 1) & MASK;
				rp -= DEC_LIMB_DIGITS;
			}
		}
		if (carry)
			x[z++] = carry;
		rp += DEC_LIMB_DIGITS - rpm9;
	}

	/* Upscale by 2^29 per pass until integer part reaches ~2^112 */
	while (rp < DEC_LIMB_DIGITS * B1B_DIG ||
	       (rp == DEC_LIMB_DIGITS * B1B_DIG && x[a] < f128_th[0])) {
		uint32_t carry = 0;
		e2 -= 29;
		for (k = (z - 1) & MASK; ; k = (k - 1) & MASK) {
			uint64_t tmp = ((uint64_t)x[k] << 29) + carry;
			if (tmp >= DEC_RADIX) {
				carry = (uint32_t)(tmp / DEC_RADIX);
				x[k] = (uint32_t)(tmp % DEC_RADIX);
			} else {
				carry = 0;
				x[k] = (uint32_t)tmp;
			}
			if (k == ((z - 1) & MASK) && k != a && !x[k])
				z = k;
			if (k == a)
				break;
		}
		if (carry) {
			rp += DEC_LIMB_DIGITS;
			a = (a - 1) & MASK;
			if (a == z) {
				z = (z - 1) & MASK;
				x[(z - 1) & MASK] |= x[z];
			}
			x[a] = carry;
		}
	}

	/* Downscale by 2^9 (coarse) or 2^1 (fine) until integer part <= 2^113 - 1 */
	for (;;) {
		uint32_t carry = 0;
		int sh = 1;
		for (i = 0; i < B1B_DIG; i++) {
			k = (a + i) & MASK;
			if (k == z || x[k] < f128_th[i]) {
				i = B1B_DIG;
				break;
			}
			if (x[k] > f128_th[i])
				break;
		}
		if (i == B1B_DIG && rp == DEC_LIMB_DIGITS * B1B_DIG)
			break;
		if (rp > DEC_LIMB_DIGITS * (B1B_DIG + 1))
			sh = 9;
		e2 += sh;
		for (k = a; k != z; k = (k + 1) & MASK) {
			uint32_t tmp = x[k] & ((1U << sh) - 1U);
			x[k] = (x[k] >> sh) + carry;
			carry = (DEC_RADIX >> sh) * tmp;
			if (k == a && !x[k]) {
				a = (a + 1) & MASK;
				i--;
				rp -= DEC_LIMB_DIGITS;
			}
		}
		if (carry) {
			if (((z + 1) & MASK) != a) {
				x[z] = carry;
				z = (z + 1) & MASK;
			} else {
				x[(z - 1) & MASK] |= 1U;
			}
		}
	}

	/* Pack the 4 integer limbs into a 113-bit significand */
	uint64_t m_hi = 0, m_lo = 0;
	for (i = 0; i < B1B_DIG; i++) {
		if (((a + i) & MASK) == z) {
			x[z] = 0;
			z = (z + 1) & MASK;
		}
		u128_mul1e9_add(&m_hi, &m_lo, x[(a + i) & MASK]);
	}

	/* Compare fractional tail x[a + 4 .. z) against 0.5 ULP (5 * 10^8) */
	int rem_half_cmp = -1;
	int rem_nonzero = 0;
	if (((a + B1B_DIG) & MASK) != z) {
		uint32_t t = x[(a + B1B_DIG) & MASK];
		int more = (((a + B1B_DIG + 1) & MASK) != z);
		if (t < DEC_HALF_RADIX) {
			rem_half_cmp = -1;
			rem_nonzero = (t != 0 || more);
		} else if (t > DEC_HALF_RADIX) {
			rem_half_cmp = 1;
			rem_nonzero = 1;
		} else {
			rem_half_cmp = more ? 1 : 0;
			rem_nonzero = 1;
		}
	}

	if (m_hi || m_lo) {
		while (!(m_hi & F128_IMPLICIT)) {
			m_hi = (m_hi << 1) | (m_lo >> 63);
			m_lo <<= 1;
			e2--;
			if (rem_half_cmp > 0)
				m_lo |= 1;
		}
	}

	return round_pack_f128(sign, (long long)e2 + F128_MANT_BITS, m_hi, m_lo,
		rem_half_cmp, rem_nonzero);
}

static _Float128 strtof128_impl(const char *restrict nptr,
	char **restrict endptr, locale_t loc)
{
	const char *s = nptr;
	const char *dp;
	size_t dplen;
	int sign = 0;

	f128_get_radix(loc, &dp, &dplen);
	if (loc && loc != LC_GLOBAL_LOCALE) {
		while (isspace_l((unsigned char)*s, loc))
			s++;
	} else {
		while (isspace((unsigned char)*s))
			s++;
	}

	if (*s == '+' || *s == '-') {
		sign = (*s == '-');
		s++;
	}

	/* inf / infinity */
	if ((s[0] | 32) == 'i' && (s[1] | 32) == 'n' && (s[2] | 32) == 'f') {
		s += 3;
		if ((s[0] | 32) == 'i' && (s[1] | 32) == 'n' &&
		    (s[2] | 32) == 'i' && (s[3] | 32) == 't' &&
		    (s[4] | 32) == 'y')
			s += 5;
		if (endptr)
			*endptr = (char *)s;
		return f128_inf(sign);
	}

	/* nan / nan(n-char-sequence) */
	if ((s[0] | 32) == 'n' && (s[1] | 32) == 'a' && (s[2] | 32) == 'n') {
		s += 3;
		if (*s == '(') {
			const char *q = s + 1;
			while ((unsigned)*q - '0' < 10U ||
			       ((unsigned)*q | 32U) - 'a' < 26U ||
			       *q == '_')
				q++;
			if (*q == ')')
				s = q + 1;
		}
		if (endptr)
			*endptr = (char *)s;
		return f128_nan(sign);
	}

	/* 0x / 0X hexadecimal floating-point literal */
	if (s[0] == '0' && (s[1] | 32) == 'x') {
		const char *hx = s + 2;
		const char *cur = hx;
		_Float128 val = parse_hex_f128(&cur, sign, dp, dplen);
		if (cur != hx) {
			if (endptr)
				*endptr = (char *)cur;
			return val;
		}
		if (endptr)
			*endptr = (char *)(s + 1);
		return f128_zero(sign);
	}

	int converted = 0;
	const char *cur = s;
	_Float128 val = parse_dec_f128(&cur, sign, dp, dplen, &converted);
	if (!converted) {
		if (endptr)
			*endptr = (char *)nptr;
		return f128_zero(0);
	}
	if (endptr)
		*endptr = (char *)cur;
	return val;
}

_Float128 strtof128_l(const char *restrict nptr, char **restrict endptr,
	locale_t loc)
{
	return strtof128_impl(nptr, endptr, loc);
}

_Float128 strtof128(const char *restrict nptr, char **restrict endptr)
{
	return strtof128_impl(nptr, endptr, 0);
}
