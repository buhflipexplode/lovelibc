#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include "float128_impl.h"

/*
 * Exact IEEE-754 binary128 to string formatting (strfromf128).
 *
 * Decimal conversion invariant:
 *   Decompose finite non-zero x = M * 2^e2 with integer 1 <= M < 2^113, convert
 *   M into up to 4 base-10^9 limbs in big[a..z) with `r` anchored at the 10^0
 *   (ones) limb, and shift by e2:
 *     - e2 > 0 : multiply limbs by 2^sh (sh <= 29, since 10^9 * 2^29 < 2^64),
 *                prepending carry limbs before `a`.
 *     - e2 < 0 : divide limbs by 2^sh (sh <= 9, since 2^9 divides 10^9),
 *                appending fractional limbs past `r` and truncating beyond the
 *                requested decimal precision while keeping a sticky remainder.
 */

#define F128_HEX_FRAC_NIBS  28
#define F128_HEX_TOTAL_NIBS 29

struct out_buf {
	char *dest;
	size_t cap;
	size_t pos;
	int overflow;
};

static void ob_putc(struct out_buf *ob, char ch)
{
	if (ob->overflow)
		return;
	if (ob->pos >= (size_t)INT_MAX) {
		ob->overflow = 1;
		return;
	}
	if (ob->dest && ob->pos + 1 < ob->cap)
		ob->dest[ob->pos] = ch;
	ob->pos++;
}

static void ob_puts(struct out_buf *ob, const char *s, size_t n)
{
	size_t i;
	for (i = 0; i < n; i++)
		ob_putc(ob, s[i]);
}

static void ob_pad(struct out_buf *ob, char ch, size_t n)
{
	while (n--)
		ob_putc(ob, ch);
}

static char *fmt_u32(uint32_t x, char *end)
{
	do {
		*--end = (char)('0' + (x % 10U));
		x /= 10U;
	} while (x);
	return end;
}

static char *fmt_i32_exp(int e, char *end, int min_digits, char echar)
{
	uint32_t ae = e < 0 ? (uint32_t)(-e) : (uint32_t)e;
	char *p = fmt_u32(ae, end);
	while ((int)(end - p) < min_digits)
		*--p = '0';
	*--p = e < 0 ? '-' : '+';
	*--p = echar;
	return p;
}

/* Divide 128-bit (hi:lo) in place by 10^9 via three 64-bit / 32-bit steps */
static uint32_t u128_div_1e9(uint64_t *hi, uint64_t *lo)
{
	const uint64_t D = DEC_RADIX;
	uint64_t qh = *hi / D;
	uint64_t r1 = *hi % D;
	uint64_t mid = (r1 << 32) | (*lo >> 32);
	uint64_t qm = mid / D;
	uint64_t r2 = mid % D;
	uint64_t bot = (r2 << 32) | (*lo & 0xffffffffULL);
	uint64_t qb = bot / D;
	uint32_t rem = (uint32_t)(bot % D);

	*hi = qh;
	*lo = (qm << 32) | qb;
	return rem;
}

static void format_hex_f128(struct out_buf *ob, int sign, int exp_biased,
	uint64_t m_hi, uint64_t m_lo, int prec, int upper,
	const char *dp, size_t dplen)
{
	const char *xdigs = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	int rmode = fegetround();
	int nibs[F128_HEX_TOTAL_NIBS];
	int e2, i, last;
	char ebuf[16], *estr;

	if (sign)
		ob_putc(ob, '-');
	ob_puts(ob, upper ? "0X" : "0x", 2);

	if (exp_biased == 0 && m_hi == 0 && m_lo == 0) {
		ob_putc(ob, '0');
		if (prec > 0) {
			ob_puts(ob, dp, dplen);
			ob_pad(ob, '0', (size_t)prec);
		}
		ob_puts(ob, upper ? "P+0" : "p+0", 3);
		return;
	}

	if (exp_biased == 0) {
		e2 = F128_MIN_NORMAL_EXP;
		while (!(m_hi & F128_IMPLICIT)) {
			m_hi = (m_hi << 1) | (m_lo >> 63);
			m_lo <<= 1;
			e2--;
		}
	} else {
		e2 = exp_biased - F128_EXP_BIAS;
		m_hi |= F128_IMPLICIT;
	}

	/* Extract leading bit (nibs[0] == 1) + 28 hex fraction nibbles (112 bits) */
	nibs[0] = (int)(m_hi >> F128_HI_FRAC_BITS) & 0xf;
	for (i = 0; i < 12; i++)
		nibs[1 + i] = (int)((m_hi >> (44 - 4 * i)) & 0xf);
	for (i = 0; i < 16; i++)
		nibs[13 + i] = (int)((m_lo >> (60 - 4 * i)) & 0xf);

	if (prec >= 0 && prec < F128_HEX_FRAC_NIBS) {
		int d = nibs[1 + prec];
		int rest = 0;
		for (i = 2 + prec; i < F128_HEX_TOTAL_NIBS; i++) {
			if (nibs[i]) {
				rest = 1;
				break;
			}
		}
		int rem_nz = (d != 0) || rest;
		int half_cmp = (d < 8) ? -1 : ((d > 8 || rest) ? 1 : 0);
		if (f128_round_up(rmode, sign, nibs[prec] & 1, half_cmp, rem_nz)) {
			int pos = prec;
			while (pos >= 0 && ++nibs[pos] == 16) {
				nibs[pos] = 0;
				pos--;
			}
			if (nibs[0] >= 2) {
				/* Renormalize 2.000... -> 1.000... * 2^(e2 + 1) */
				int carry = nibs[0] & 1;
				nibs[0] >>= 1;
				for (i = 1; i <= prec; i++) {
					int next_c = nibs[i] & 1;
					nibs[i] = (nibs[i] >> 1) | (carry << 3);
					carry = next_c;
				}
				e2++;
			}
		}
	}

	last = F128_HEX_FRAC_NIBS;
	if (prec < 0) {
		while (last > 0 && nibs[last] == 0)
			last--;
	} else if (prec < F128_HEX_FRAC_NIBS) {
		last = prec;
	}

	ob_putc(ob, xdigs[nibs[0]]);
	if (last > 0 || prec > 0) {
		ob_puts(ob, dp, dplen);
		for (i = 1; i <= last; i++)
			ob_putc(ob, xdigs[nibs[i]]);
		if (prec > F128_HEX_FRAC_NIBS)
			ob_pad(ob, '0', (size_t)(prec - F128_HEX_FRAC_NIBS));
	}

	estr = fmt_i32_exp(e2, ebuf + sizeof ebuf, 1, upper ? 'P' : 'p');
	ob_puts(ob, estr, (size_t)(ebuf + sizeof ebuf - estr));
}

static void format_dec_f128(struct out_buf *ob, int sign, int exp_biased,
	uint64_t m_hi, uint64_t m_lo, int p, char t,
	const char *dp, size_t dplen)
{
	/* 16384 * log10(2) / 9 ~= 548 integer limbs; 16494 / 9 ~= 1833 frac limbs */
	uint32_t big[1850];
	uint32_t *a, *d, *r, *z;
	int big_cap = (int)(sizeof big / sizeof *big);
	int rmode = fegetround();
	int i, j, e = 0, e2;

	if (p < 0)
		p = 6;

	if (exp_biased == 0 && m_hi == 0 && m_lo == 0) {
		if (sign)
			ob_putc(ob, '-');
		ob_putc(ob, '0');
		if ((t | 32) == 'g')
			return;
		if (p > 0) {
			ob_puts(ob, dp, dplen);
			ob_pad(ob, '0', (size_t)p);
		}
		if ((t | 32) != 'f') {
			ob_putc(ob, t);
			ob_puts(ob, "+00", 3);
		}
		return;
	}

	if (exp_biased == 0) {
		e2 = F128_MIN_NORMAL_EXP - F128_MANT_BITS;
	} else {
		e2 = (exp_biased - F128_EXP_BIAS) - F128_MANT_BITS;
		m_hi |= F128_IMPLICIT;
	}

	/* Place 113-bit integer significand into big-endian base-10^9 limbs */
	uint32_t init[4];
	int ninit = 0;
	while (m_hi || m_lo || ninit == 0)
		init[ninit++] = u128_div_1e9(&m_hi, &m_lo);

	a = (e2 < 0) ? big : (big + big_cap - 14);
	z = a;
	for (i = ninit - 1; i >= 0; i--)
		*z++ = init[i];
	r = z - 1;

	while (e2 > 0) {
		uint32_t carry = 0;
		int sh = e2 < 29 ? e2 : 29;
		for (d = z - 1; d >= a; d--) {
			uint64_t x = ((uint64_t)*d << sh) + carry;
			*d = (uint32_t)(x % DEC_RADIX);
			carry = (uint32_t)(x / DEC_RADIX);
		}
		if (carry)
			*--a = carry;
		while (z > a && !z[-1])
			z--;
		e2 -= sh;
	}

	while (e2 < 0) {
		uint32_t carry = 0, *b;
		int sh = (-e2) < 9 ? (-e2) : 9;
		int need = 1 + (p + F128_MANT_DIG / 3 + 8) / DEC_LIMB_DIGITS;
		for (d = a; d < z; d++) {
			uint32_t rm = *d & ((1U << sh) - 1U);
			*d = (*d >> sh) + carry;
			carry = (DEC_RADIX >> sh) * rm;
		}
		if (!*a)
			a++;
		if (carry && z < big + big_cap)
			*z++ = carry;
		b = ((t | 32) == 'f') ? r : a;
		int avail = (int)(big + big_cap - b);
		if (need > avail)
			need = avail;
		if (z - b > need)
			z = b + need;
		e2 += sh;
	}

	if (a < z) {
		uint32_t pw;
		for (pw = 10, e = DEC_LIMB_DIGITS * (int)(r - a); *a >= pw; pw *= 10, e++)
			;
	}

	/* Round at the requested decimal digit position j past the ones limb `r` */
	j = p - ((t | 32) != 'f') * e - ((t | 32) == 'g' && p);
	if (j < DEC_LIMB_DIGITS * (int)(z - r - 1)) {
		uint32_t pw, x;
		d = r + 1 + ((j + DEC_LIMB_DIGITS * 16384) / DEC_LIMB_DIGITS - 16384);
		j = (j + DEC_LIMB_DIGITS * 16384) % DEC_LIMB_DIGITS;
		for (pw = 10, j++; j < DEC_LIMB_DIGITS; pw *= 10, j++)
			;
		x = *d % pw;
		if (x || d + 1 != z) {
			uint32_t half = pw / 2U;
			int half_cmp = (x < half) ? -1 : ((x > half || d + 1 != z) ? 1 : 0);
			int lsb = (int)((*d / pw) & 1U);
			if (pw == DEC_RADIX && d > a)
				lsb = (int)(d[-1] & 1U);
			*d -= x;
			if (f128_round_up(rmode, sign, lsb, half_cmp, 1)) {
				*d += pw;
				while (*d >= DEC_RADIX) {
					*d-- = 0;
					if (d < a)
						*--a = 0;
					(*d)++;
				}
				uint32_t pw2;
				for (pw2 = 10, e = DEC_LIMB_DIGITS * (int)(r - a); *a >= pw2; pw2 *= 10, e++)
					;
			}
		}
		if (z > d + 1)
			z = d + 1;
	}
	for (; z > a && !z[-1]; z--)
		;

	/* C23 %g/%G: select fixed (%f/%F) when -4 <= e < p, else scientific (%e/%E), and strip trailing zeros */
	if ((t | 32) == 'g') {
		int upper = (t == 'G');
		if (!p)
			p = 1;
		if (p > e && e >= -4) {
			t = upper ? 'F' : 'f';
			p -= e + 1;
		} else {
			t = upper ? 'E' : 'e';
			p--;
		}
		if (z > a && z[-1]) {
			uint32_t pw;
			for (pw = 10, j = 0; z[-1] % pw == 0; pw *= 10, j++)
				;
		} else {
			j = DEC_LIMB_DIGITS;
		}
		int mx = DEC_LIMB_DIGITS * (int)(z - r - 1) - j + (((t | 32) == 'f') ? 0 : e);
		if (mx < 0)
			mx = 0;
		if (p > mx)
			p = mx;
	}

	if (sign)
		ob_putc(ob, '-');

	if ((t | 32) == 'f') {
		if (a > r)
			a = r;
		for (d = a; d <= r; d++) {
			char buf9[DEC_LIMB_DIGITS];
			char *s = fmt_u32(*d, buf9 + DEC_LIMB_DIGITS);
			if (d != a)
				while (s > buf9)
					*--s = '0';
			else if (s == buf9 + DEC_LIMB_DIGITS)
				*--s = '0';
			ob_puts(ob, s, (size_t)(buf9 + DEC_LIMB_DIGITS - s));
		}
		if (p > 0)
			ob_puts(ob, dp, dplen);
		for (; d < z && p > 0; d++, p -= DEC_LIMB_DIGITS) {
			char buf9[DEC_LIMB_DIGITS];
			char *s = fmt_u32(*d, buf9 + DEC_LIMB_DIGITS);
			while (s > buf9)
				*--s = '0';
			ob_puts(ob, buf9, (size_t)(p < DEC_LIMB_DIGITS ? p : DEC_LIMB_DIGITS));
		}
		if (p > 0)
			ob_pad(ob, '0', (size_t)p);
	} else {
		char ebuf[16], *estr;
		if (z <= a)
			z = a + 1;
		for (d = a; d < z && p >= 0; d++) {
			char buf9[DEC_LIMB_DIGITS];
			char *s = fmt_u32(*d, buf9 + DEC_LIMB_DIGITS);
			if (s == buf9 + DEC_LIMB_DIGITS)
				*--s = '0';
			if (d != a) {
				while (s > buf9)
					*--s = '0';
			} else {
				ob_putc(ob, *s++);
				if (p > 0)
					ob_puts(ob, dp, dplen);
			}
			int n = (int)(buf9 + DEC_LIMB_DIGITS - s);
			if (n > p)
				n = p;
			ob_puts(ob, s, (size_t)n);
			p -= n;
		}
		if (p > 0)
			ob_pad(ob, '0', (size_t)p);
		estr = fmt_i32_exp(e, ebuf + sizeof ebuf, 2, t);
		ob_puts(ob, estr, (size_t)(ebuf + sizeof ebuf - estr));
	}
}

int strfromf128(char *restrict dest, size_t size,
	const char *restrict format, _Float128 f)
{
	char fmt[8];
	int prec = -1;
	char spec;
	int saved_errno;
	uint64_t hi = 0, lo = 0;
	const char *dp;
	size_t dplen;

	if (__strfrom_parse(format, &prec, 0, fmt) < 0)
		return -1;
	spec = fmt[prec >= 0 ? 3 : 1];

	saved_errno = errno;
	f128_unpack(f, &hi, &lo);

	int sign = (hi & F128_SIGN_BIT) != 0;
	int exp_biased = (int)((hi >> F128_HI_FRAC_BITS) & F128_EXP_MAX);
	uint64_t m_hi = hi & F128_FRAC_HI;
	uint64_t m_lo = lo;

	f128_get_radix(0, &dp, &dplen);

	struct out_buf ob = { dest, size, 0, 0 };

	if (exp_biased == F128_EXP_MAX) {
		int upper = (spec >= 'A' && spec <= 'Z');
		if (sign)
			ob_putc(&ob, '-');
		ob_puts(&ob, (m_hi == 0 && m_lo == 0)
			? (upper ? "INF" : "inf")
			: (upper ? "NAN" : "nan"), 3);
	} else if ((spec | 32) == 'a') {
		format_hex_f128(&ob, sign, exp_biased, m_hi, m_lo, prec,
			spec == 'A', dp, dplen);
	} else {
		format_dec_f128(&ob, sign, exp_biased, m_hi, m_lo, prec,
			spec, dp, dplen);
	}

	if (size > 0 && dest)
		dest[ob.pos < size ? ob.pos : size - 1] = '\0';

	if (ob.overflow) {
		errno = EOVERFLOW;
		return -1;
	}
	errno = saved_errno;
	return (int)ob.pos;
}
