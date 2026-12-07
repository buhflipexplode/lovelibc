#include "stdio_impl.h"
#include "stdio_chk.h"
#include "libc.h"
#include <errno.h>
#include <ctype.h>
#include <limits.h>
#include <string.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <wchar.h>
#include <inttypes.h>
#include <math.h>
#include <float.h>
#include <printf.h>

weak hidden int __printf_custom_enabled(void)
{
	return 0;
}

__attribute__((__weak__))
size_t __printf_match_mod_mb(const char *, unsigned short *);

__attribute__((__weak__))
int __printf_spec_query(int, const struct printf_info *, size_t, int *, int *,
                        printf_function **);

__attribute__((__weak__))
int __printf_extract_arg(int, va_list *, void *);

/* Some useful macros */

#define MAX(a,b) ((a)>(b) ? (a) : (b))
#define MIN(a,b) ((a)<(b) ? (a) : (b))

/* Convenient bit representation for modifier flags, which all fall
 * within 31 codepoints of the space character. */

#define ALT_FORM   (1U<<'#'-' ')
#define ZERO_PAD   (1U<<'0'-' ')
#define LEFT_ADJ   (1U<<'-'-' ')
#define PAD_POS    (1U<<' '-' ')
#define MARK_POS   (1U<<'+'-' ')
#define GROUPED    (1U<<'\''-' ')

#define FLAGMASK (ALT_FORM|ZERO_PAD|LEFT_ADJ|PAD_POS|MARK_POS|GROUPED)

/* State machine to accept length modifiers + conversion specifiers.
 * Result is 0 on failure, or an argument type to pop on success. */

enum {
	BARE, LPRE, LLPRE, HPRE, HHPRE, BIGLPRE,
	ZTPRE, JPRE,
	STOP,
	PTR, INT, UINT, ULLONG,
	LONG, ULONG,
	SHORT, USHORT, CHAR, UCHAR,
	LLONG, SIZET, IMAX, UMAX, PDIFF, UIPTR,
	DBL, LDBL,
	NOARG,
	MAXSTATE,
	CUSTOM_NL_ARG = MAXSTATE
};

#define S(x) [(x)-'A']

static const unsigned char states[]['z'-'A'+1] = {
	{ /* 0: bare types */
		S('d') = INT, S('i') = INT,
		S('b') = UINT, S('B') = UINT,
		S('o') = UINT, S('u') = UINT, S('x') = UINT, S('X') = UINT,
		S('e') = DBL, S('f') = DBL, S('g') = DBL, S('a') = DBL,
		S('E') = DBL, S('F') = DBL, S('G') = DBL, S('A') = DBL,
		S('c') = INT, S('C') = UINT,
		S('s') = PTR, S('S') = PTR, S('p') = UIPTR, S('n') = PTR,
		S('m') = NOARG,
		S('l') = LPRE, S('h') = HPRE, S('L') = BIGLPRE,
		S('z') = ZTPRE, S('j') = JPRE, S('t') = ZTPRE,
	}, { /* 1: l-prefixed */
		S('d') = LONG, S('i') = LONG,
		S('b') = ULONG, S('B') = ULONG,
		S('o') = ULONG, S('u') = ULONG, S('x') = ULONG, S('X') = ULONG,
		S('e') = DBL, S('f') = DBL, S('g') = DBL, S('a') = DBL,
		S('E') = DBL, S('F') = DBL, S('G') = DBL, S('A') = DBL,
		S('c') = UINT, S('s') = PTR, S('n') = PTR,
		S('l') = LLPRE,
	}, { /* 2: ll-prefixed */
		S('d') = LLONG, S('i') = LLONG,
		S('b') = ULLONG, S('B') = ULLONG,
		S('o') = ULLONG, S('u') = ULLONG,
		S('x') = ULLONG, S('X') = ULLONG,
		S('n') = PTR,
	}, { /* 3: h-prefixed */
		S('d') = SHORT, S('i') = SHORT,
		S('b') = USHORT, S('B') = USHORT,
		S('o') = USHORT, S('u') = USHORT,
		S('x') = USHORT, S('X') = USHORT,
		S('n') = PTR,
		S('h') = HHPRE,
	}, { /* 4: hh-prefixed */
		S('d') = CHAR, S('i') = CHAR,
		S('b') = UCHAR, S('B') = UCHAR,
		S('o') = UCHAR, S('u') = UCHAR,
		S('x') = UCHAR, S('X') = UCHAR,
		S('n') = PTR,
	}, { /* 5: L-prefixed */
		S('e') = LDBL, S('f') = LDBL, S('g') = LDBL, S('a') = LDBL,
		S('E') = LDBL, S('F') = LDBL, S('G') = LDBL, S('A') = LDBL,
		S('n') = PTR,
	}, { /* 6: z- or t-prefixed (assumed to be same size) */
		S('d') = PDIFF, S('i') = PDIFF,
		S('b') = SIZET, S('B') = SIZET,
		S('o') = SIZET, S('u') = SIZET,
		S('x') = SIZET, S('X') = SIZET,
		S('n') = PTR,
	}, { /* 7: j-prefixed */
		S('d') = IMAX, S('i') = IMAX,
		S('b') = UMAX, S('B') = UMAX,
		S('o') = UMAX, S('u') = UMAX,
		S('x') = UMAX, S('X') = UMAX,
		S('n') = PTR,
	}
};

#define OOB(x) ((unsigned)(x)-'A' > 'z'-'A')

union arg
{
	uintmax_t i;
	long double f;
	void *p;
};

static void pop_arg(union arg *arg, int type, va_list *ap)
{
	switch (type) {
	       case PTR:	arg->p = va_arg(*ap, void *);
	break; case INT:	arg->i = va_arg(*ap, int);
	break; case UINT:	arg->i = va_arg(*ap, unsigned int);
	break; case LONG:	arg->i = va_arg(*ap, long);
	break; case ULONG:	arg->i = va_arg(*ap, unsigned long);
	break; case ULLONG:	arg->i = va_arg(*ap, unsigned long long);
	break; case SHORT:	arg->i = (short)va_arg(*ap, int);
	break; case USHORT:	arg->i = (unsigned short)va_arg(*ap, int);
	break; case CHAR:	arg->i = (signed char)va_arg(*ap, int);
	break; case UCHAR:	arg->i = (unsigned char)va_arg(*ap, int);
	break; case LLONG:	arg->i = va_arg(*ap, long long);
	break; case SIZET:	arg->i = va_arg(*ap, size_t);
	break; case IMAX:	arg->i = va_arg(*ap, intmax_t);
	break; case UMAX:	arg->i = va_arg(*ap, uintmax_t);
	break; case PDIFF:	arg->i = va_arg(*ap, ptrdiff_t);
	break; case UIPTR:	arg->i = (uintptr_t)va_arg(*ap, void *);
	break; case DBL:	arg->f = va_arg(*ap, double);
	break; case LDBL:	arg->f = va_arg(*ap, long double);
	}
}

static void out(FILE *f, const char *s, size_t l)
{
	if (!ferror(f)) __fwritex((void *)s, l, f);
}

static void pad(FILE *f, char c, int w, int l, int fl)
{
	char pad[256];
	if (fl & (LEFT_ADJ | ZERO_PAD) || l >= w) return;
	l = w - l;
	memset(pad, c, l>sizeof pad ? sizeof pad : l);
	for (; l >= sizeof pad; l -= sizeof pad)
		out(f, pad, sizeof pad);
	out(f, pad, l);
}

static const char xdigits[16] = {
	"0123456789ABCDEF"
};

static char *fmt_x(uintmax_t x, char *s, int lower)
{
	for (; x; x>>=4) *--s = xdigits[(x&15)]|lower;
	return s;
}

static char *fmt_b(uintmax_t x, char *s)
{
	for (; x; x>>=1) *--s = '0' + (x&1);
	return s;
}

static char *fmt_o(uintmax_t x, char *s)
{
	for (; x; x>>=3) *--s = '0' + (x&7);
	return s;
}

static char *fmt_u(uintmax_t x, char *s)
{
	unsigned long y;
	for (   ; x>ULONG_MAX; x/=10) *--s = '0' + x%10;
	for (y=x;       y>=10; y/=10) *--s = '0' + y%10;
	if (y) *--s = '0' + y;
	return s;
}

/* Do not override this check. The floating point printing code below
 * depends on the float.h constants being right. If they are wrong, it
 * may overflow the stack. */
#if LDBL_MANT_DIG == 53
typedef char compiler_defines_long_double_incorrectly[9-(int)sizeof(long double)];
#endif

static int fmt_fp(FILE *f, long double y, int w, int p, int fl, int t, int ps)
{
	int max_mant_dig = (ps==BIGLPRE) ? LDBL_MANT_DIG : DBL_MANT_DIG;
	int max_exp = (ps==BIGLPRE) ? LDBL_MAX_EXP : DBL_MAX_EXP;
	/* One slot for 29 bits left of radix point, a slot for every 29-21=8
	 * bits right of the radix point, and one final zero slot. */
	int max_mant_slots = 1 + (max_mant_dig-29+7)/8 + 1;
	int max_exp_slots = (max_exp+max_mant_dig+28+8)/9;
	int bufsize = max_mant_slots + max_exp_slots;
	uint32_t big[bufsize];
	uint32_t *a, *d, *r, *z;
	int e2=0, e, i, j, l;
	char buf[9+LDBL_MANT_DIG/4], *s;
	const char *prefix="-0X+0X 0X-0x+0x 0x";
	int pl;
	char ebuf0[3*sizeof(int)], *ebuf=&ebuf0[3*sizeof(int)], *estr;

	pl=1;
	if (signbit(y)) {
		y=-y;
	} else if (fl & MARK_POS) {
		prefix+=3;
	} else if (fl & PAD_POS) {
		prefix+=6;
	} else prefix++, pl=0;

	if (!isfinite(y)) {
		char *s = (t&32)?"inf":"INF";
		if (y!=y) s=(t&32)?"nan":"NAN";
		pad(f, ' ', w, 3+pl, fl&~ZERO_PAD);
		out(f, prefix, pl);
		out(f, s, 3);
		pad(f, ' ', w, 3+pl, fl^LEFT_ADJ);
		return MAX(w, 3+pl);
	}

	y = frexpl(y, &e2) * 2;
	if (y) e2--;

	if ((t|32)=='a') {
		if (t&32) prefix += 9;
		pl += 2;

		if (p>=0 && p<(LDBL_MANT_DIG-1+3)/4) {
			double round = scalbn(1, LDBL_MANT_DIG-1-(p*4));
			if (*prefix=='-') {
				y=-y;
				y-=round;
				y+=round;
				y=-y;
			} else {
				y+=round;
				y-=round;
			}
		}

		estr=fmt_u(e2<0 ? -e2 : e2, ebuf);
		if (estr==ebuf) *--estr='0';
		*--estr = (e2<0 ? '-' : '+');
		*--estr = t+('p'-'a');

		s=buf;
		do {
			int x=y;
			*s++=xdigits[x]|(t&32);
			y=16*(y-x);
			if (s-buf==1 && (y||p>0||(fl&ALT_FORM))) *s++='.';
		} while (y);

		if (p > INT_MAX-2-(ebuf-estr)-pl)
			return -1;
		if (p && s-buf-2 < p)
			l = (p+2) + (ebuf-estr);
		else
			l = (s-buf) + (ebuf-estr);

		pad(f, ' ', w, pl+l, fl);
		out(f, prefix, pl);
		pad(f, '0', w, pl+l, fl^ZERO_PAD);
		out(f, buf, s-buf);
		pad(f, '0', l-(ebuf-estr)-(s-buf), 0, 0);
		out(f, estr, ebuf-estr);
		pad(f, ' ', w, pl+l, fl^LEFT_ADJ);
		return MAX(w, pl+l);
	}
	if (p<0) p=6;

	if (y) y *= 0x1p28, e2-=28;

	if (e2<0) a=r=z=big;
	else a=r=z=big+sizeof(big)/sizeof(*big) - max_mant_slots - 1;

	do {
		*z = y;
		y = 1000000000*(y-*z++);
	} while (y);

	while (e2>0) {
		uint32_t carry=0;
		int sh=MIN(29,e2);
		for (d=z-1; d>=a; d--) {
			uint64_t x = ((uint64_t)*d<<sh)+carry;
			*d = x % 1000000000;
			carry = x / 1000000000;
		}
		if (carry) *--a = carry;
		while (z>a && !z[-1]) z--;
		e2-=sh;
	}
	while (e2<0) {
		uint32_t carry=0, *b;
		int sh=MIN(9,-e2), need=1+(p+LDBL_MANT_DIG/3U+8)/9;
		for (d=a; d<z; d++) {
			uint32_t rm = *d & (1<<sh)-1;
			*d = (*d>>sh) + carry;
			carry = (1000000000>>sh) * rm;
		}
		if (!*a) a++;
		if (carry) *z++ = carry;
		/* Avoid (slow!) computation past requested precision */
		b = (t|32)=='f' ? r : a;
		if (z-b > need) z = b+need;
		e2+=sh;
	}

	if (a<z) for (i=10, e=9*(r-a); *a>=i; i*=10, e++);
	else e=0;

	/* Perform rounding: j is precision after the radix (possibly neg) */
	j = p - ((t|32)!='f')*e - ((t|32)=='g' && p);
	if (j < 9*(z-r-1)) {
		uint32_t x;
		/* We avoid C's broken division of negative numbers */
		d = r + 1 + ((j+9*LDBL_MAX_EXP)/9 - LDBL_MAX_EXP);
		j += 9*LDBL_MAX_EXP;
		j %= 9;
		for (i=10, j++; j<9; i*=10, j++);
		x = *d % i;
		/* Are there any significant digits past j? */
		if (x || d+1!=z) {
			long double round = 2/LDBL_EPSILON;
			long double small;
			if ((*d/i & 1) || (i==1000000000 && d>a && (d[-1]&1)))
				round += 2;
			if (x<i/2) small=0x0.8p0;
			else if (x==i/2 && d+1==z) small=0x1.0p0;
			else small=0x1.8p0;
			if (pl && *prefix=='-') round*=-1, small*=-1;
			*d -= x;
			/* Decide whether to round by probing round+small */
			if (round+small != round) {
				*d = *d + i;
				while (*d > 999999999) {
					*d--=0;
					if (d<a) *--a=0;
					(*d)++;
				}
				for (i=10, e=9*(r-a); *a>=i; i*=10, e++);
			}
		}
		if (z>d+1) z=d+1;
	}
	for (; z>a && !z[-1]; z--);
	
	if ((t|32)=='g') {
		if (!p) p++;
		if (p>e && e>=-4) {
			t--;
			p-=e+1;
		} else {
			t-=2;
			p--;
		}
		if (!(fl&ALT_FORM)) {
			/* Count trailing zeros in last place */
			if (z>a && z[-1]) for (i=10, j=0; z[-1]%i==0; i*=10, j++);
			else j=9;
			if ((t|32)=='f')
				p = MIN(p,MAX(0,9*(z-r-1)-j));
			else
				p = MIN(p,MAX(0,9*(z-r-1)+e-j));
		}
	}
	if (p > INT_MAX-1-(p || (fl&ALT_FORM)))
		return -1;
	l = 1 + p + (p || (fl&ALT_FORM));
	if ((t|32)=='f') {
		if (e > INT_MAX-l) return -1;
		if (e>0) l+=e;
	} else {
		estr=fmt_u(e<0 ? -e : e, ebuf);
		while(ebuf-estr<2) *--estr='0';
		*--estr = (e<0 ? '-' : '+');
		*--estr = t;
		if (ebuf-estr > INT_MAX-l) return -1;
		l += ebuf-estr;
	}

	if (l > INT_MAX-pl) return -1;
	pad(f, ' ', w, pl+l, fl);
	out(f, prefix, pl);
	pad(f, '0', w, pl+l, fl^ZERO_PAD);

	if ((t|32)=='f') {
		if (a>r) a=r;
		for (d=a; d<=r; d++) {
			char *s = fmt_u(*d, buf+9);
			if (d!=a) while (s>buf) *--s='0';
			else if (s==buf+9) *--s='0';
			out(f, s, buf+9-s);
		}
		if (p || (fl&ALT_FORM)) out(f, ".", 1);
		for (; d<z && p>0; d++, p-=9) {
			char *s = fmt_u(*d, buf+9);
			while (s>buf) *--s='0';
			out(f, s, MIN(9,p));
		}
		pad(f, '0', p+9, 9, 0);
	} else {
		if (z<=a) z=a+1;
		for (d=a; d<z && p>=0; d++) {
			char *s = fmt_u(*d, buf+9);
			if (s==buf+9) *--s='0';
			if (d!=a) while (s>buf) *--s='0';
			else {
				out(f, s++, 1);
				if (p>0||(fl&ALT_FORM)) out(f, ".", 1);
			}
			out(f, s, MIN(buf+9-s, p));
			p -= buf+9-s;
		}
		pad(f, '0', p+18, 18, 0);
		out(f, estr, ebuf-estr);
	}

	pad(f, ' ', w, pl+l, fl^LEFT_ADJ);

	return MAX(w, pl+l);
}

static int getint(char **s) {
	int i;
	for (i=0; isdigit(**s); (*s)++) {
		if (i > INT_MAX/10U || **s-'0' > INT_MAX-10*i) i = -1;
		else i = 10*i + (**s-'0');
	}
	return i;
}

static int parse_argpos(char **sp)
{
	char *p = *sp;
	unsigned n = 0;
	int leading_zero;
	if (!isdigit((unsigned char)*p)) return -1;
	leading_zero = (*p == '0');
	while (isdigit((unsigned char)*p)) {
		if (n <= NL_ARGMAX) n = 10 * n + (unsigned)(*p - '0');
		p++;
	}
	if (*p != '$') return -1;
	if (leading_zero || n < 1 || n > NL_ARGMAX) return -2;
	*sp = p + 1;
	return (int)n;
}

static int w_state_for_size(size_t sz)
{
	if (sz == sizeof(signed char)) return HHPRE;
	if (sz == sizeof(short)) return HPRE;
	if (sz == sizeof(int)) return BARE;
	if (sz == sizeof(long)) return LPRE;
	return LLPRE;
}

static int parse_w_mod(char **sp)
{
	char *p = *sp;
	int fast = 0;
	size_t sz;
	if (*p != 'w') return -1;
	p++;
	if (*p == 'f') { fast = 1; p++; }
	if (p[0] == '8' && !isdigit((unsigned char)p[1])) {
		p += 1;
		sz = fast ? sizeof(int_fast8_t) : sizeof(int8_t);
	} else if (p[0] == '1' && p[1] == '6' && !isdigit((unsigned char)p[2])) {
		p += 2;
		sz = fast ? sizeof(int_fast16_t) : sizeof(int16_t);
	} else if (p[0] == '3' && p[1] == '2' && !isdigit((unsigned char)p[2])) {
		p += 2;
		sz = fast ? sizeof(int_fast32_t) : sizeof(int32_t);
	} else if (p[0] == '6' && p[1] == '4' && !isdigit((unsigned char)p[2])) {
		p += 2;
		sz = fast ? sizeof(int_fast64_t) : sizeof(int64_t);
	} else {
		return -1;
	}
	*sp = p;
	return w_state_for_size(sz);
}

struct printf_ext_slot {
	int pa_type;
	int size;
	void *ptr;
	union {
		long double ld;
		long long ll;
		void *p;
		unsigned char buf[32];
	} inline_buf;
};

static int ext_slot_to_arg(const struct printf_ext_slot *es, unsigned st, union arg *arg)
{
	if (st == PTR) {
		arg->p = *(void *const *)es->ptr;
		return 0;
	}
	if (st == UIPTR) {
		arg->i = (uintptr_t)*(void *const *)es->ptr;
		return 0;
	}
	if (st == DBL) {
		if ((es->pa_type & ~PA_FLAG_MASK) == PA_FLOAT)
			arg->f = (long double)*(const float *)es->ptr;
		else
			arg->f = (long double)*(const double *)es->ptr;
		return 0;
	}
	if (st == LDBL) {
		if (es->pa_type & PA_FLAG_LONG_DOUBLE)
			arg->f = *(const long double *)es->ptr;
		else
			arg->f = (long double)*(const double *)es->ptr;
		return 0;
	}
	/* Integer conversions */
	if (es->pa_type & PA_FLAG_LONG_LONG) {
		long long v = *(const long long *)es->ptr;
		switch (st) {
		case ULLONG: arg->i = (unsigned long long)v; return 0;
		case LLONG:  arg->i = (long long)v; return 0;
		case UMAX:   arg->i = (uintmax_t)v; return 0;
		case IMAX:   arg->i = (intmax_t)v; return 0;
		case SIZET:  arg->i = (size_t)v; return 0;
		case PDIFF:  arg->i = (ptrdiff_t)v; return 0;
		default:     arg->i = (uintmax_t)v; return 0;
		}
	}
	if (es->pa_type & PA_FLAG_LONG) {
		long v = *(const long *)es->ptr;
		switch (st) {
		case ULONG:  arg->i = (unsigned long)v; return 0;
		case LONG:   arg->i = (long)v; return 0;
		case ULLONG: arg->i = (unsigned long)v; return 0;
		case LLONG:  arg->i = (long)v; return 0;
		case SIZET:  arg->i = (size_t)v; return 0;
		case PDIFF:  arg->i = (ptrdiff_t)v; return 0;
		case UMAX:   arg->i = (uintmax_t)(unsigned long)v; return 0;
		case IMAX:   arg->i = (intmax_t)v; return 0;
		default:     arg->i = (uintmax_t)v; return 0;
		}
	}
	{
		int v = *(const int *)es->ptr;
		switch (st) {
		case UINT:   arg->i = (unsigned int)v; return 0;
		case INT:    arg->i = (int)v; return 0;
		case USHORT: arg->i = (unsigned short)v; return 0;
		case SHORT:  arg->i = (short)v; return 0;
		case UCHAR:  arg->i = (unsigned char)v; return 0;
		case CHAR:   arg->i = (signed char)v; return 0;
		case ULONG:  arg->i = (unsigned long)(unsigned int)v; return 0;
		case LONG:   arg->i = (long)v; return 0;
		case ULLONG: arg->i = (unsigned long long)(unsigned int)v; return 0;
		case LLONG:  arg->i = (long long)v; return 0;
		case SIZET:  arg->i = (size_t)(unsigned int)v; return 0;
		case PDIFF:  arg->i = (ptrdiff_t)v; return 0;
		case UMAX:   arg->i = (uintmax_t)(unsigned int)v; return 0;
		case IMAX:   arg->i = (intmax_t)v; return 0;
		default:     arg->i = (uintmax_t)v; return 0;
		}
	}
}

static void free_ext_nl(struct printf_ext_slot *ext_nl)
{
	int i;
	if (!ext_nl) return;
	for (i = 1; i <= NL_ARGMAX; i++) {
		if (ext_nl[i].ptr && ext_nl[i].ptr != ext_nl[i].inline_buf.buf)
			free(ext_nl[i].ptr);
	}
	free(ext_nl);
}

static int printf_core(FILE *f, const char *fmt, va_list *ap, union arg *nl_arg, int *nl_type, struct printf_ext_slot **ext_nl_p, int flag)
{
	char *a, *z, *s=(char *)fmt;
	unsigned l10n=0, fl;
	int w, p, xp;
	union arg arg;
	int argpos;
	unsigned st, ps;
	int cnt=0, l=0;
	int ro=-1;
	int custom_on = __printf_custom_enabled();
	size_t i;
	char buf[sizeof(uintmax_t)*CHAR_BIT];
	const char *prefix;
	int t, pl;
	wchar_t wc[2], *ws;
	char mb[4];

	for (;;) {
		/* This error is only specified for snprintf, but since it's
		 * unspecified for other forms, do the same. Stop immediately
		 * on overflow; otherwise %n could produce wrong results. */
		if (l > INT_MAX - cnt) goto overflow;

		/* Update output count, end loop when fmt is exhausted */
		cnt += l;
		if (!*s) break;

		/* Handle literal text and %% format specifiers */
		for (a=s; *s && *s!='%'; s++);
		for (z=s; s[0]=='%' && s[1]=='%'; z++, s+=2);
		if (z-a > INT_MAX-cnt) goto overflow;
		l = z-a;
		if (f) out(f, a, l);
		if (l) continue;

		s++;
		argpos = parse_argpos(&s);
		if (argpos == -2) goto inval;
		if (argpos > 0) l10n = 1;

		int i18n = 0, star_prec = 0;

		/* Read modifier flags */
		for (fl=0; ; s++) {
			if ((unsigned)*s-' '<32 && (FLAGMASK&(1U<<*s-' ')))
				fl |= 1U<<*s-' ';
			else if (*s == 'I')
				i18n = 1;
			else
				break;
		}

		/* Read field width */
		if (*s=='*') {
			char *p2 = s + 1;
			int wpos = parse_argpos(&p2);
			if (wpos == -2) goto inval;
			if (wpos > 0) {
				l10n=1;
				if (!f) nl_type[wpos] = INT, w = 0;
				else w = nl_arg[wpos].i;
				s = p2;
			} else if (!l10n) {
				w = f ? va_arg(*ap, int) : 0;
				s++;
			} else goto inval;
			if (w==INT_MIN) goto overflow;
			if (w<0) fl|=LEFT_ADJ, w=-w;
		} else if ((w=getint(&s))<0) goto overflow;

		/* Read precision */
		if (*s=='.' && s[1]=='*') {
			char *p2 = s + 2;
			int ppos = parse_argpos(&p2);
			star_prec = 1;
			if (ppos == -2) goto inval;
			if (ppos > 0) {
				l10n=1;
				if (!f) nl_type[ppos] = INT, p = 0;
				else p = nl_arg[ppos].i;
				s = p2;
			} else if (!l10n) {
				p = f ? va_arg(*ap, int) : 0;
				s+=2;
			} else goto inval;
			xp = (p>=0);
		} else if (*s=='.') {
			s++;
			p = getint(&s);
			xp = 1;
		} else {
			p = -1;
			xp = 0;
		}

		if (custom_on && (__printf_match_mod_mb || __printf_spec_query)) {
			char *mod_start = s;
			struct printf_info info = {0};
			int qtypes_buf[16], qsizes_buf[16];
			int *qtypes = qtypes_buf, *qsizes = qsizes_buf;
			printf_function *cfunc = 0;
			int ndata = -1;

			info.alt = !!(fl & ALT_FORM);
			info.left = !!(fl & LEFT_ADJ);
			info.space = !!(fl & PAD_POS);
			info.showsign = !!(fl & MARK_POS);
			info.group = !!(fl & GROUPED);
			info.i18n = i18n;
			info.pad = (!info.left && (fl & ZERO_PAD)) ? '0' : ' ';
			info.width = w;
			info.prec = (!f && star_prec) ? -1 : (xp ? p : -1);

			for (;;) {
				unsigned short umask = 0;
				size_t mlen = __printf_match_mod_mb
					? __printf_match_mod_mb(s, &umask) : 0;
				if (mlen > 0) {
					info.user |= umask;
					s += mlen;
					continue;
				}
				if (*s == 'h') {
					s++;
					if (*s == 'h') { s++; info.is_char = 1; }
					else info.is_short = 1;
				} else if (*s == 'l') {
					s++;
					if (*s == 'l') { s++; info.is_long_double = 1; }
					else info.is_long = 1;
				} else if (*s == 'L') {
					s++; info.is_long_double = 1;
				} else if (*s == 'q' && strchr("diouxXbB", s[1]) && s[1]) {
					s++; info.is_long_double = 1;
				} else if (*s == 'j') {
					s++;
					if (sizeof(intmax_t) > sizeof(long)) info.is_long_double = 1;
					else info.is_long = 1;
				} else if (*s == 'z') {
					s++;
					if (sizeof(size_t) > sizeof(long)) info.is_long_double = 1;
					else info.is_long = 1;
				} else if (*s == 't') {
					s++;
					if (sizeof(ptrdiff_t) > sizeof(long)) info.is_long_double = 1;
					else info.is_long = 1;
				} else if (*s == 'w') {
					int wp = parse_w_mod(&s);
					if (wp < 0) break;
					if (wp == HHPRE) info.is_char = 1;
					else if (wp == HPRE) info.is_short = 1;
					else if (wp == LPRE) info.is_long = 1;
					else if (wp == LLPRE) info.is_long_double = 1;
				} else {
					break;
				}
			}

			if (!*s) goto inval;
			if (__printf_spec_query && (unsigned char)*s > 0) {
				info.spec = (unsigned char)*s;
				ndata = __printf_spec_query((unsigned char)*s, &info, 16,
				                            qtypes, qsizes, &cfunc);
				if (ndata > 16) {
					int *dt = malloc((size_t)ndata * sizeof(int));
					int *ds = malloc((size_t)ndata * sizeof(int));
					if (!dt || !ds) {
						free(dt);
						free(ds);
						return -1;
					}
					qtypes = dt;
					qsizes = ds;
					ndata = __printf_spec_query((unsigned char)*s, &info,
					                            (size_t)ndata, qtypes, qsizes, &cfunc);
				}
			}

			if (ndata >= 0) {
				s++;
				if (!f) {
					int k;
					if (argpos >= 0) {
						if (ndata == 0 || argpos + ndata - 1 > NL_ARGMAX) {
							if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
							goto inval;
						}
						if (!*ext_nl_p) {
							*ext_nl_p = calloc(NL_ARGMAX + 1, sizeof **ext_nl_p);
							if (!*ext_nl_p) {
								if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
								return -1;
							}
						}
						for (k = 0; k < ndata; k++) {
							nl_type[argpos + k] = CUSTOM_NL_ARG;
							(*ext_nl_p)[argpos + k].pa_type = qtypes[k];
							(*ext_nl_p)[argpos + k].size = qsizes[k];
						}
						if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
						l = 0;
						continue;
					}
					if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
					if (ndata > 0) return 0;
					l = 0;
					continue;
				} else {
					typedef struct {
						union { long double ld; long long ll; void *p; unsigned char buf[32]; } u;
					} inline_slot;
	void *ptrs_storage[16];
	void **slot_ptrs = ptrs_storage;
	const void *ptrs_buf[16];
	const void **arg_ptrs = ptrs_buf;
	inline_slot vals_buf[16];
	void *heap_vals[16];
	void **heap_ptrs = heap_vals;
	int k, cr, extract_err = 0;
	va_list ap_saved;

	if (ndata > 16) {
		arg_ptrs = malloc((size_t)ndata * sizeof *arg_ptrs);
		slot_ptrs = malloc((size_t)ndata * sizeof *slot_ptrs);
		heap_ptrs = calloc((size_t)ndata, sizeof *heap_ptrs);
		if (!arg_ptrs || !slot_ptrs || !heap_ptrs) {
			free((void *)arg_ptrs);
			free(slot_ptrs);
			free(heap_ptrs);
			if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
			return -1;
		}
	} else if (ndata > 0) {
		memset(heap_ptrs, 0, (size_t)ndata * sizeof *heap_ptrs);
	}

	if (argpos >= 0) {
		if (ndata == 0 || argpos + ndata - 1 > NL_ARGMAX || !*ext_nl_p) {
			if (arg_ptrs != ptrs_buf) { free((void *)arg_ptrs); free(slot_ptrs); free(heap_ptrs); }
			if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
			goto inval;
		}
		for (k = 0; k < ndata; k++) {
			int qt = qtypes[k];
			if (((qt & ~PA_FLAG_MASK) >= PA_LAST) && !(qt & PA_FLAG_PTR))
				arg_ptrs[k] = &(*ext_nl_p)[argpos + k].ptr;
			else
				arg_ptrs[k] = (*ext_nl_p)[argpos + k].ptr;
		}
	} else if (ndata > 0) {
		va_copy(ap_saved, *ap);
		for (k = 0; k < ndata; k++) {
			size_t sz = qsizes[k] > 0 ? (size_t)qsizes[k] : 0;
			void *dst;
			if (sz > sizeof(vals_buf[0]) || k >= 16) {
				size_t asz = sz > sizeof(vals_buf[0]) ? sz : sizeof(vals_buf[0]);
				dst = calloc(1, asz);
				heap_ptrs[k] = dst;
			} else {
				memset(&vals_buf[k], 0, sizeof(vals_buf[k]));
				dst = vals_buf[k].u.buf;
			}
			if (!dst || !__printf_extract_arg ||
			    __printf_extract_arg(qtypes[k], ap, dst) < 0) {
				extract_err = 1;
				break;
			}
			if (((qtypes[k] & ~PA_FLAG_MASK) >= PA_LAST) && !(qtypes[k] & PA_FLAG_PTR)) {
				slot_ptrs[k] = dst;
				arg_ptrs[k] = &slot_ptrs[k];
			} else {
				arg_ptrs[k] = dst;
			}
		}
	}

	if (extract_err) {
		for (k = 0; k < ndata; k++) free(heap_ptrs[k]);
		if (arg_ptrs != ptrs_buf) { free((void *)arg_ptrs); free(slot_ptrs); free(heap_ptrs); }
		if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
		if (argpos < 0 && ndata > 0) va_end(ap_saved);
		goto inval;
	}

	cr = cfunc(f, &info, arg_ptrs);

	for (k = 0; k < ndata; k++) free(heap_ptrs[k]);
	if (arg_ptrs != ptrs_buf) { free((void *)arg_ptrs); free(slot_ptrs); free(heap_ptrs); }
					if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }

					if (cr == -2) {
						if (argpos < 0 && ndata > 0) {
							va_end(*ap);
							va_copy(*ap, ap_saved);
							va_end(ap_saved);
						}
						s = mod_start;
					} else {
						if (argpos < 0 && ndata > 0) va_end(ap_saved);
						if (cr < 0) return -1;
						if (cr > INT_MAX - cnt) goto overflow;
						cnt += cr;
						l = 0;
						continue;
					}
				}
			} else {
				if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
				s = mod_start;
			}
		}

		/* Format specifier state machine */
		if (*s == 'w') {
			int wp = parse_w_mod(&s);
			if (wp < 0 || OOB(*s)) goto inval;
			switch (*s) {
			case 'b': case 'B': case 'd': case 'i':
			case 'o': case 'u': case 'x': case 'X':
			case 'n':
				ps = wp;
				st = states[ps]S(*s++);
				break;
			default:
				goto inval;
			}
		} else {
			st=0;
			do {
				if (OOB(*s)) goto inval;
				ps=st;
				st=states[st]S(*s++);
			} while (st-1<STOP);
		}
		if (!st) goto inval;

		/* Check validity of argument type (nl/normal) */
		if (st==NOARG) {
			if (argpos>=0) goto inval;
		} else {
			if (argpos>=0) {
				if (!f) nl_type[argpos]=st;
				else if (nl_type[argpos]==CUSTOM_NL_ARG && *ext_nl_p) {
					if (ext_slot_to_arg(&(*ext_nl_p)[argpos], st, &arg) < 0)
						goto inval;
				} else arg=nl_arg[argpos];
			} else if (f) pop_arg(&arg, st, ap);
			else return 0;
		}

		if (!f) continue;

		/* Do not process any new directives once in error state. */
		if (ferror(f)) return -1;

		z = buf + sizeof(buf);
		prefix = "-+   0X0x";
		pl = 0;
		t = s[-1];

		/* Transform ls,lc -> S,C */
		if (ps && (t&15)==3) t&=~32;

		/* - and 0 flags are mutually exclusive */
		if (fl & LEFT_ADJ) fl &= ~ZERO_PAD;

		switch(t) {
		case 'n':
			if (flag > 0) {
				if (ro < 0) ro = __fmt_is_readonly(fmt);
				if (!ro) __chk_fail();
			}
			switch(ps) {
			case BARE: *(int *)arg.p = cnt; break;
			case LPRE: *(long *)arg.p = cnt; break;
			case LLPRE: *(long long *)arg.p = cnt; break;
			case HPRE: *(unsigned short *)arg.p = cnt; break;
			case HHPRE: *(unsigned char *)arg.p = cnt; break;
			case ZTPRE: *(size_t *)arg.p = cnt; break;
			case JPRE: *(uintmax_t *)arg.p = cnt; break;
			}
			continue;
		case 'p':
			p = MAX(p, 2*sizeof(void*));
			t = 'x';
			fl |= ALT_FORM;
		case 'x': case 'X':
			a = fmt_x(arg.i, z, t&32);
			if (arg.i && (fl & ALT_FORM)) prefix+=(t>>4), pl=2;
			goto ifmt_tail;
		case 'b': case 'B':
			a = fmt_b(arg.i, z);
			if (arg.i && (fl & ALT_FORM)) {
				prefix = (t == 'b') ? "0b" : "0B";
				pl = 2;
			}
			goto ifmt_tail;
		case 'o':
			a = fmt_o(arg.i, z);
			if ((fl&ALT_FORM) && p<z-a+1) p=z-a+1;
			goto ifmt_tail;
		case 'd': case 'i':
			pl=1;
			if (arg.i>INTMAX_MAX) {
				arg.i=-arg.i;
			} else if (fl & MARK_POS) {
				prefix++;
			} else if (fl & PAD_POS) {
				prefix+=2;
			} else pl=0;
		case 'u':
			a = fmt_u(arg.i, z);
		ifmt_tail:
			if (xp && p<0) goto overflow;
			if (xp) fl &= ~ZERO_PAD;
			if (!arg.i && !p) {
				a=z;
				break;
			}
			p = MAX(p, z-a + !arg.i);
			break;
		narrow_c:
		case 'c':
			*(a=z-(p=1))=arg.i;
			fl &= ~ZERO_PAD;
			break;
		case 'm':
			if (1) a = strerror(errno); else
		case 's':
			a = arg.p ? arg.p : "(null)";
			z = a + strnlen(a, p<0 ? INT_MAX : p);
			if (p<0 && *z) goto overflow;
			p = z-a;
			fl &= ~ZERO_PAD;
			break;
		case 'C':
			if (!arg.i) goto narrow_c;
			wc[0] = arg.i;
			wc[1] = 0;
			arg.p = wc;
			p = -1;
		case 'S':
			ws = arg.p;
			for (i=l=0; i<p && *ws && (l=wctomb(mb, *ws++))>=0 && l<=p-i; i+=l);
			if (l<0) return -1;
			if (i > INT_MAX) goto overflow;
			p = i;
			pad(f, ' ', w, p, fl);
			ws = arg.p;
			for (i=0; i<0U+p && *ws && i+(l=wctomb(mb, *ws++))<=p; i+=l)
				out(f, mb, l);
			pad(f, ' ', w, p, fl^LEFT_ADJ);
			l = w>p ? w : p;
			continue;
		case 'e': case 'f': case 'g': case 'a':
		case 'E': case 'F': case 'G': case 'A':
			if (xp && p<0) goto overflow;
			l = fmt_fp(f, arg.f, w, p, fl, t, ps);
			if (l<0) goto overflow;
			continue;
		}

		if (p < z-a) p = z-a;
		if (p > INT_MAX-pl) goto overflow;
		if (w < pl+p) w = pl+p;
		if (w > INT_MAX-cnt) goto overflow;

		pad(f, ' ', w, pl+p, fl);
		out(f, prefix, pl);
		pad(f, '0', w, pl+p, fl^ZERO_PAD);
		pad(f, '0', p, z-a, 0);
		out(f, a, z-a);
		pad(f, ' ', w, pl+p, fl^LEFT_ADJ);

		l = w;
	}

	if (f) return cnt;
	if (!l10n) return 0;

	size_t max_arg = 0;
	for (i=1; i<=NL_ARGMAX; i++)
		if (nl_type[i]) max_arg = i;
	for (i=1; i<=max_arg; i++) {
		if (nl_type[i] == CUSTOM_NL_ARG && *ext_nl_p) {
			struct printf_ext_slot *es = &(*ext_nl_p)[i];
			size_t sz = es->size > (int)sizeof(es->inline_buf)
				? (size_t)es->size : sizeof(es->inline_buf);
			void *dst = (es->size > (int)sizeof(es->inline_buf))
				? calloc(1, sz)
				: memset(es->inline_buf.buf, 0, sizeof(es->inline_buf));
			if (!dst || !__printf_extract_arg ||
			    __printf_extract_arg(es->pa_type, ap, dst) < 0) {
				if (dst && dst != es->inline_buf.buf) free(dst);
				goto inval;
			}
			es->ptr = dst;
		} else {
			pop_arg(nl_arg+i, nl_type[i] ? nl_type[i] : INT, ap);
		}
	}
	return 1;

inval:
	errno = EINVAL;
	return -1;
overflow:
	errno = EOVERFLOW;
	return -1;
}

hidden int __vfprintf_chk_impl(FILE *restrict f, const char *restrict fmt, va_list ap, int flag)
{
	va_list ap2;
	int nl_type[NL_ARGMAX+1] = {0};
	union arg nl_arg[NL_ARGMAX+1];
	struct printf_ext_slot *ext_nl = 0;
	unsigned char internal_buf[80], *saved_buf = 0;
	int olderr;
	int ret;

	/* the copy allows passing va_list* even if va_list is an array */
	va_copy(ap2, ap);
	if (printf_core(0, fmt, &ap2, nl_arg, nl_type, &ext_nl, 0) < 0) {
		free_ext_nl(ext_nl);
		va_end(ap2);
		return -1;
	}

	FLOCK(f);
	olderr = f->flags & F_ERR;
	f->flags &= ~F_ERR;
	if (!f->buf_size) {
		saved_buf = f->buf;
		f->buf = internal_buf;
		f->buf_size = sizeof internal_buf;
		f->wpos = f->wbase = f->wend = 0;
	}
	if (!f->wend && __towrite(f)) ret = -1;
	else ret = printf_core(f, fmt, &ap2, nl_arg, nl_type, &ext_nl, flag);
	if (saved_buf) {
		f->write(f, 0, 0);
		if (!f->wpos) ret = -1;
		f->buf = saved_buf;
		f->buf_size = 0;
		f->wpos = f->wbase = f->wend = 0;
	}
	if (ferror(f)) ret = -1;
	f->flags |= olderr;
	FUNLOCK(f);
	free_ext_nl(ext_nl);
	va_end(ap2);
	return ret;
}

int vfprintf(FILE *restrict f, const char *restrict fmt, va_list ap)
{
	return __vfprintf_chk_impl(f, fmt, ap, 0);
}
