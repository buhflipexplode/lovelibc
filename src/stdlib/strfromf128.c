#define _GNU_SOURCE
#include <errno.h>
#include <fenv.h>
#include <langinfo.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "float128_impl.h"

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

static uint32_t u128_div_1e9(uint64_t *hi, uint64_t *lo)
{
	const uint64_t D = 1000000000ULL;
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

static int parse_strfrom_fmt(const char *format, int *prec, char *spec)
{
	const char *p;
	int has_prec = 0;
	int val = 0;

	if (!format || *format != '%')
		abort();
	p = format + 1;
	if (*p == '.') {
		has_prec = 1;
		p++;
		while (*p >= '0' && *p <= '9') {
			int d = *p - '0';
			if (val > (INT_MAX - d) / 10) {
				errno = EOVERFLOW;
				return -1;
			}
			val = val * 10 + d;
			p++;
		}
	}
	switch (*p) {
	case 'a': case 'A':
	case 'e': case 'E':
	case 'f': case 'F':
	case 'g': case 'G':
		*spec = *p;
		break;
	default:
		abort();
	}
	if (p[1] != '\0')
		abort();
	*prec = has_prec ? val : -1;
	return 0;
}

static int format_hex_f128(struct out_buf *ob, int sign, int exp_biased,
	uint64_t m_hi, uint64_t m_lo, int prec, int upper,
	const char *dp, size_t dplen)
{
	static const char xdigs[] = "0123456789abcdef";
	int rmode = fegetround();

	if (sign)
		ob_putc(ob, '-');
	ob_putc(ob, '0');
	ob_putc(ob, upper ? 'X' : 'x');

	if (exp_biased == 0 && m_hi == 0 && m_lo == 0) {
		ob_putc(ob, '0');
		if (prec > 0) {
			ob_puts(ob, dp, dplen);
			ob_pad(ob, '0', (size_t)prec);
		}
		ob_puts(ob, upper ? "P+0" : "p+0", 3);
		return 0;
	}

	int e2;
	if (exp_biased == 0) {
		e2 = -16382;
		while (!(m_hi & F128_IMPLICIT)) {
			m_hi = (m_hi << 1) | (m_lo >> 63);
			m_lo <<= 1;
			e2--;
		}
	} else {
		e2 = exp_biased - F128_EXP_BIAS;
		m_hi |= F128_IMPLICIT;
	}

	int nibs[29];
	int i;
	nibs[0] = (int)(m_hi >> 48) & 0xf;
	for (i = 0; i < 12; i++)
		nibs[1 + i] = (int)((m_hi >> (44 - 4 * i)) & 0xf);
	for (i = 0; i < 16; i++)
		nibs[13 + i] = (int)((m_lo >> (60 - 4 * i)) & 0xf);

	if (prec >= 0 && prec < 28) {
		int d = nibs[1 + prec];
		int rest = 0;
		for (i = 2 + prec; i < 29; i++) {
			if (nibs[i]) {
				rest = 1;
				break;
			}
		}
		int rem_nz = (d != 0) || rest;
		int half_cmp = (d < 8) ? -1 : ((d > 8 || rest) ? 1 : 0);
		int lsb = nibs[prec] & 1;
		if (f128_round_up(rmode, sign, lsb, half_cmp, rem_nz)) {
			int pos = prec;
			while (pos >= 0 && ++nibs[pos] == 16) {
				nibs[pos] = 0;
				pos--;
			}
			if (nibs[0] >= 2) {
				/* Keep 1.xxxx normalized */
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

	int last = 28;
	if (prec < 0) {
		while (last > 0 && nibs[last] == 0)
			last--;
	} else {
		last = prec < 28 ? prec : 28;
	}

	char leadc = xdigs[nibs[0]];
	if (upper && leadc >= 'a')
		leadc -= 32;
	ob_putc(ob, leadc);

	if (last > 0 || prec > 0) {
		ob_puts(ob, dp, dplen);
		for (i = 1; i <= last; i++) {
			char c = xdigs[nibs[i]];
			if (upper && c >= 'a')
				c -= 32;
			ob_putc(ob, c);
		}
		if (prec > 28)
			ob_pad(ob, '0', (size_t)(prec - 28));
	}

	char ebuf[16];
	char *estr = fmt_i32_exp(e2, ebuf + sizeof ebuf, 1, upper ? 'P' : 'p');
	ob_puts(ob, estr, (size_t)(ebuf + sizeof ebuf - estr));
	return 0;
}

static int format_dec_f128(struct out_buf *ob, int sign, int exp_biased,
	uint64_t m_hi, uint64_t m_lo, int p, char t,
	const char *dp, size_t dplen)
{
	/* max_mant_slots = 13, max_exp_slots = 1837 */
	uint32_t big[1850];
	uint32_t *a, *d, *r, *z;
	int big_cap = (int)(sizeof big / sizeof *big);
	int rmode = fegetround();
	int i, j, e = 0;

	if (p < 0)
		p = 6;

	if (exp_biased == 0 && m_hi == 0 && m_lo == 0) {
		if (sign)
			ob_putc(ob, '-');
		if ((t | 32) == 'g') {
			ob_putc(ob, '0');
			return 0;
		}
		if ((t | 32) == 'f') {
			ob_putc(ob, '0');
			if (p > 0) {
				ob_puts(ob, dp, dplen);
				ob_pad(ob, '0', (size_t)p);
			}
			return 0;
		}
		ob_putc(ob, '0');
		if (p > 0) {
			ob_puts(ob, dp, dplen);
			ob_pad(ob, '0', (size_t)p);
		}
		ob_putc(ob, t);
		ob_puts(ob, "+00", 3);
		return 0;
	}

	int e2;
	if (exp_biased == 0) {
		e2 = -16382 - 112;
	} else {
		e2 = (exp_biased - F128_EXP_BIAS) - 112;
		m_hi |= F128_IMPLICIT;
	}

	/* Convert 113-bit integer mantissa to base-10^9 limbs in reverse, then place */
	uint32_t init[4];
	int ninit = 0;
	while (m_hi || m_lo || ninit == 0) {
		init[ninit++] = u128_div_1e9(&m_hi, &m_lo);
	}

	if (e2 < 0)
		a = big;
	else
		a = big + big_cap - 14;
	z = a;
	for (i = ninit - 1; i >= 0; i--)
		*z++ = init[i];
	r = z - 1;

	while (e2 > 0) {
		uint32_t carry = 0;
		int sh = e2 < 29 ? e2 : 29;
		for (d = z - 1; d >= a; d--) {
			uint64_t x = ((uint64_t)*d << sh) + carry;
			*d = (uint32_t)(x % 1000000000ULL);
			carry = (uint32_t)(x / 1000000000ULL);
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
		int need = 1 + (p + F128_MANT_DIG / 3 + 8) / 9;
		for (d = a; d < z; d++) {
			uint32_t rm = *d & ((1U << sh) - 1U);
			*d = (*d >> sh) + carry;
			carry = (1000000000U >> sh) * rm;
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
		for (pw = 10, e = 9 * (int)(r - a); *a >= pw; pw *= 10, e++)
			;
	} else {
		e = 0;
	}

	j = p - ((t | 32) != 'f') * e - ((t | 32) == 'g' && p);
	if (j < 9 * (int)(z - r - 1)) {
		uint32_t pw, x;
		d = r + 1 + ((j + 9 * 16384) / 9 - 16384);
		j += 9 * 16384;
		j %= 9;
		for (pw = 10, j++; j < 9; pw *= 10, j++)
			;
		x = *d % pw;
		if (x || d + 1 != z) {
			uint32_t half = pw / 2U;
			int rem_nz = 1;
			int half_cmp = (x < half) ? -1
				: ((x > half || d + 1 != z) ? 1 : 0);
			int lsb = (int)((*d / pw) & 1U);
			if (pw == 1000000000U && d > a)
				lsb = (int)(d[-1] & 1U);
			*d -= x;
			if (f128_round_up(rmode, sign, lsb, half_cmp, rem_nz)) {
				*d += pw;
				while (*d > 999999999U) {
					*d-- = 0;
					if (d < a)
						*--a = 0;
					(*d)++;
				}
				uint32_t pw2;
				for (pw2 = 10, e = 9 * (int)(r - a); *a >= pw2; pw2 *= 10, e++)
					;
			}
		}
		if (z > d + 1)
			z = d + 1;
	}
	for (; z > a && !z[-1]; z--)
		;

	if ((t | 32) == 'g') {
		if (!p)
			p++;
		if (p > e && e >= -4) {
			t--;
			p -= e + 1;
		} else {
			t -= 2;
			p--;
		}
		if (z > a && z[-1]) {
			uint32_t pw;
			for (pw = 10, j = 0; z[-1] % pw == 0; pw *= 10, j++)
				;
		} else {
			j = 9;
		}
		if ((t | 32) == 'f') {
			int mx = 9 * (int)(z - r - 1) - j;
			if (mx < 0) mx = 0;
			if (p > mx) p = mx;
		} else {
			int mx = 9 * (int)(z - r - 1) + e - j;
			if (mx < 0) mx = 0;
			if (p > mx) p = mx;
		}
	}

	if (sign)
		ob_putc(ob, '-');

	if ((t | 32) == 'f') {
		if (a > r)
			a = r;
		for (d = a; d <= r; d++) {
			char buf9[9];
			char *s = fmt_u32(*d, buf9 + 9);
			if (d != a)
				while (s > buf9)
					*--s = '0';
			else if (s == buf9 + 9)
				*--s = '0';
			ob_puts(ob, s, (size_t)(buf9 + 9 - s));
		}
		if (p > 0)
			ob_puts(ob, dp, dplen);
		for (; d < z && p > 0; d++, p -= 9) {
			char buf9[9];
			char *s = fmt_u32(*d, buf9 + 9);
			while (s > buf9)
				*--s = '0';
			ob_puts(ob, buf9, (size_t)(p < 9 ? p : 9));
		}
		if (p > 0)
			ob_pad(ob, '0', (size_t)p);
	} else {
		if (z <= a)
			z = a + 1;
		for (d = a; d < z && p >= 0; d++) {
			char buf9[9];
			char *s = fmt_u32(*d, buf9 + 9);
			if (s == buf9 + 9)
				*--s = '0';
			if (d != a)
				while (s > buf9)
					*--s = '0';
			else {
				ob_putc(ob, *s++);
				if (p > 0)
					ob_puts(ob, dp, dplen);
			}
			int n = (int)(buf9 + 9 - s);
			if (n > p)
				n = p;
			ob_puts(ob, s, (size_t)n);
			p -= n;
		}
		if (p > 0)
			ob_pad(ob, '0', (size_t)p);
		char ebuf[16];
		char *estr = fmt_i32_exp(e, ebuf + sizeof ebuf, 2, t);
		ob_puts(ob, estr, (size_t)(ebuf + sizeof ebuf - estr));
	}
	return 0;
}

int strfromf128(char *restrict dest, size_t size,
	const char *restrict format, _Float128 f)
{
	int prec = -1;
	char spec = 0;

	if (parse_strfrom_fmt(format, &prec, &spec) < 0)
		return -1;

	int saved_errno = errno;
	uint64_t hi = 0, lo = 0;
	f128_unpack(f, &hi, &lo);

	int sign = (hi & F128_SIGN_BIT) != 0;
	int exp_biased = (int)((hi >> 48) & F128_EXP_MAX);
	uint64_t m_hi = hi & F128_FRAC_HI;
	uint64_t m_lo = lo;

	const char *dp = nl_langinfo(RADIXCHAR);
	size_t dplen;
	if (!dp || !*dp) {
		dp = ".";
		dplen = 1;
	} else {
		dplen = strlen(dp);
	}

	struct out_buf ob = { dest, size, 0, 0 };

	if (exp_biased == F128_EXP_MAX) {
		int upper = (spec >= 'A' && spec <= 'Z');
		if (sign)
			ob_putc(&ob, '-');
		if (m_hi == 0 && m_lo == 0)
			ob_puts(&ob, upper ? "INF" : "inf", 3);
		else
			ob_puts(&ob, upper ? "NAN" : "nan", 3);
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
