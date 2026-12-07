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
#include <printf.h>

weak hidden int __printf_custom_enabled(void)
{
	return 0;
}

__attribute__((__weak__))
size_t __printf_match_mod_wc(const wchar_t *, unsigned short *);

__attribute__((__weak__))
int __printf_spec_query(int, const struct printf_info *, size_t, int *, int *,
                        printf_function **);

__attribute__((__weak__))
int __printf_extract_arg(int, va_list *, void *);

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

static void out(FILE *f, const wchar_t *s, size_t l)
{
	while (l-- && !ferror(f)) fputwc(*s++, f);
}

static void pad(FILE *f, int n, int fl)
{
	if ((fl & LEFT_ADJ) || !n || ferror(f)) return;
	fprintf(f, "%*s", n, "");
}

static int getint(wchar_t **s) {
	int i;
	for (i=0; iswdigit(**s); (*s)++) {
		if (i > INT_MAX/10U || **s-'0' > INT_MAX-10*i) i = -1;
		else i = 10*i + (**s-'0');
	}
	return i;
}

static int parse_argpos(wchar_t **sp)
{
	wchar_t *p = *sp;
	unsigned n = 0;
	int leading_zero;
	if (!iswdigit(*p)) return -1;
	leading_zero = (*p == L'0');
	while (iswdigit(*p)) {
		if (n <= NL_ARGMAX) n = 10 * n + (unsigned)(*p - L'0');
		p++;
	}
	if (*p != L'$') return -1;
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

static int parse_w_mod(wchar_t **sp)
{
	wchar_t *p = *sp;
	int fast = 0;
	size_t sz;
	if (*p != L'w') return -1;
	p++;
	if (*p == L'f') { fast = 1; p++; }
	if (p[0] == L'8' && !iswdigit(p[1])) {
		p += 1;
		sz = fast ? sizeof(int_fast8_t) : sizeof(int8_t);
	} else if (p[0] == L'1' && p[1] == L'6' && !iswdigit(p[2])) {
		p += 2;
		sz = fast ? sizeof(int_fast16_t) : sizeof(int16_t);
	} else if (p[0] == L'3' && p[1] == L'2' && !iswdigit(p[2])) {
		p += 2;
		sz = fast ? sizeof(int_fast32_t) : sizeof(int32_t);
	} else if (p[0] == L'6' && p[1] == L'4' && !iswdigit(p[2])) {
		p += 2;
		sz = fast ? sizeof(int_fast64_t) : sizeof(int64_t);
	} else {
		return -1;
	}
	*sp = p;
	return w_state_for_size(sz);
}

static const char sizeprefix['y'-'a'] = {
['a'-'a']='L', ['e'-'a']='L', ['f'-'a']='L', ['g'-'a']='L',
['b'-'a']='j', ['d'-'a']='j', ['i'-'a']='j', ['o'-'a']='j', ['u'-'a']='j', ['x'-'a']='j',
['p'-'a']='j'
};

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

struct wadapter {
	FILE *f;
	mbstate_t st;
	int cnt;
	int err;
};

static size_t wadapter_feed(struct wadapter *wa, const unsigned char *p, size_t n)
{
	wchar_t wbuf[64];
	size_t wlen = 0;

	while (n > 0) {
		wchar_t wc;
		size_t r = mbrtowc(&wc, (const char *)p, n, &wa->st);
		if (r == (size_t)-1) {
			wa->err = 1;
			return 0;
		}
		if (r == (size_t)-2) {
			break;
		}
		if (r == 0) {
			wc = L'\0';
			r = 1;
		}
		wbuf[wlen++] = wc;
		if (wlen == sizeof wbuf / sizeof wbuf[0]) {
			out(wa->f, wbuf, wlen);
			if (ferror(wa->f)) { wa->err = 1; return 0; }
			if ((int)wlen > INT_MAX - wa->cnt) { wa->err = 1; return 0; }
			wa->cnt += (int)wlen;
			wlen = 0;
		}
		p += r;
		n -= r;
	}
	if (wlen > 0) {
		out(wa->f, wbuf, wlen);
		if (ferror(wa->f)) { wa->err = 1; return 0; }
		if ((int)wlen > INT_MAX - wa->cnt) { wa->err = 1; return 0; }
		wa->cnt += (int)wlen;
	}
	return 1;
}

static size_t wadapter_write(FILE *wf, const unsigned char *buf, size_t len)
{
	struct wadapter *wa = wf->cookie;
	if (wf->wpos > wf->wbase) {
		if (!wadapter_feed(wa, wf->wbase, (size_t)(wf->wpos - wf->wbase))) {
			wf->wpos = wf->wbase = wf->wend = 0;
			wf->flags |= F_ERR;
			return 0;
		}
	}
	if (len > 0) {
		if (!wadapter_feed(wa, buf, len)) {
			wf->wpos = wf->wbase = wf->wend = 0;
			wf->flags |= F_ERR;
			return 0;
		}
	}
	wf->wpos = wf->wbase = wf->buf;
	wf->wend = wf->buf + wf->buf_size;
	return len;
}

static int wprintf_core(FILE *f, const wchar_t *fmt, va_list *ap, union arg *nl_arg, int *nl_type, struct printf_ext_slot **ext_nl_p, int flag)
{
	wchar_t *a, *z, *s=(wchar_t *)fmt;
	unsigned l10n=0, fl;
	int w, p, xp;
	union arg arg;
	int argpos;
	unsigned st, ps;
	int cnt=0, l=0;
	int ro=-1;
	int custom_on = __printf_custom_enabled();
	int i;
	int t;
	char *bs;
	char charfmt[16];
	wchar_t wc;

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
			else if (*s == L'I')
				i18n = 1;
			else
				break;
		}

		/* Read field width */
		if (*s=='*') {
			wchar_t *p2 = s + 1;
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
			wchar_t *p2 = s + 2;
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

		if (custom_on && (__printf_match_mod_wc || __printf_spec_query)) {
			wchar_t *mod_start = s;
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
			info.wide = 1;
			info.pad = (!info.left && (fl & ZERO_PAD)) ? L'0' : L' ';
			info.width = w;
			info.prec = (!f && star_prec) ? -1 : (xp ? p : -1);

			for (;;) {
				unsigned short umask = 0;
				size_t mlen = __printf_match_mod_wc
					? __printf_match_mod_wc(s, &umask) : 0;
				if (mlen > 0) {
					info.user |= umask;
					s += mlen;
					continue;
				}
				if (*s == L'h') {
					s++;
					if (*s == L'h') { s++; info.is_char = 1; }
					else info.is_short = 1;
				} else if (*s == L'l') {
					s++;
					if (*s == L'l') { s++; info.is_long_double = 1; }
					else info.is_long = 1;
				} else if (*s == L'L') {
					s++; info.is_long_double = 1;
				} else if (*s == L'q' && s[1] && (wint_t)s[1] < 0x80 && strchr("diouxXbB", (int)s[1])) {
					s++; info.is_long_double = 1;
				} else if (*s == L'j') {
					s++;
					if (sizeof(intmax_t) > sizeof(long)) info.is_long_double = 1;
					else info.is_long = 1;
				} else if (*s == L'z') {
					s++;
					if (sizeof(size_t) > sizeof(long)) info.is_long_double = 1;
					else info.is_long = 1;
				} else if (*s == L't') {
					s++;
					if (sizeof(ptrdiff_t) > sizeof(long)) info.is_long_double = 1;
					else info.is_long = 1;
				} else if (*s == L'w') {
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
			if (__printf_spec_query && (wint_t)*s > 0 && (wint_t)*s <= 0xff) {
				info.spec = *s;
				ndata = __printf_spec_query((int)*s, &info, 16,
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
					ndata = __printf_spec_query((int)*s, &info,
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
					struct wadapter wa = { .f = f };
					unsigned char abuf[128];
					FILE wf = {
						.flags = F_PERM | F_NORD,
						.buf = abuf,
						.buf_size = sizeof abuf,
						.wpos = abuf,
						.wbase = abuf,
						.wend = abuf + sizeof abuf,
						.write = wadapter_write,
						.lock = -1,
						.mode = 0,
						.lbf = EOF,
						.cookie = &wa,
						.locale = f->locale,
					};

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

					cr = cfunc(&wf, &info, arg_ptrs);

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
						if (wf.wpos > wf.wbase)
							wadapter_write(&wf, 0, 0);
						if (wa.err || !mbsinit(&wa.st) || (f->flags & F_ERR))
							return -1;
						if (wa.cnt > INT_MAX - cnt) goto overflow;
						cnt += wa.cnt;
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
		if (*s == L'w') {
			int wp = parse_w_mod(&s);
			if (wp < 0 || OOB(*s)) goto inval;
			switch (*s) {
			case L'b': case L'B': case L'd': case L'i':
			case L'o': case L'u': case L'x': case L'X':
			case L'n':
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

		t = s[-1];
		if (ps && (t&15)==3) t&=~32;

		switch (t) {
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
		case 'c':
		case 'C':
			if (w<1) w=1;
			pad(f, w-1, fl);
			out(f, &(wchar_t){t=='C' ? arg.i : btowc(arg.i)}, 1);
			pad(f, w-1, fl^LEFT_ADJ);
			l = w;
			continue;
		case 'S':
			a = arg.p;
			z = a + wcsnlen(a, p<0 ? INT_MAX : p);
			if (p<0 && *z) goto overflow;
			p = z-a;
			if (w<p) w=p;
			pad(f, w-p, fl);
			out(f, a, p);
			pad(f, w-p, fl^LEFT_ADJ);
			l=w;
			continue;
		case 'm':
			arg.p = strerror(errno);
		case 's':
			if (!arg.p) arg.p = "(null)";
			bs = arg.p;
			for (i=l=0; l<(p<0?INT_MAX:p) && (i=mbtowc(&wc, bs, MB_LEN_MAX))>0; bs+=i, l++);
			if (i<0) return -1;
			if (p<0 && *bs) goto overflow;
			p=l;
			if (w<p) w=p;
			pad(f, w-p, fl);
			bs = arg.p;
			while (l--) {
				i=mbtowc(&wc, bs, MB_LEN_MAX);
				bs+=i;
				out(f, &wc, 1);
			}
			pad(f, w-p, fl^LEFT_ADJ);
			l=w;
			continue;
		}

		if (xp && p<0) goto overflow;
		snprintf(charfmt, sizeof charfmt, "%%%s%s%s%s%s*.*%c%c",
			"#"+!(fl & ALT_FORM),
			"+"+!(fl & MARK_POS),
			"-"+!(fl & LEFT_ADJ),
			" "+!(fl & PAD_POS),
			"0"+!(fl & ZERO_PAD),
			sizeprefix[(t|32)-'a'], t);

		switch (t|32) {
		case 'a': case 'e': case 'f': case 'g':
			l = fprintf(f, charfmt, w, p, arg.f);
			break;
		case 'b': case 'd': case 'i': case 'o': case 'u': case 'x': case 'p':
			l = fprintf(f, charfmt, w, p, arg.i);
			break;
		}
	}

	if (f) return cnt;
	if (!l10n) return 0;

	int max_arg = 0;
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

hidden int __vfwprintf_chk_impl(FILE *restrict f, const wchar_t *restrict fmt, va_list ap, int flag)
{
	va_list ap2;
	int nl_type[NL_ARGMAX+1] = {0};
	union arg nl_arg[NL_ARGMAX+1];
	struct printf_ext_slot *ext_nl = 0;
	int olderr;
	int ret;

	/* the copy allows passing va_list* even if va_list is an array */
	va_copy(ap2, ap);
	if (wprintf_core(0, fmt, &ap2, nl_arg, nl_type, &ext_nl, 0) < 0) {
		free_ext_nl(ext_nl);
		va_end(ap2);
		return -1;
	}

	FLOCK(f);
	fwide(f, 1);
	olderr = f->flags & F_ERR;
	f->flags &= ~F_ERR;
	ret = wprintf_core(f, fmt, &ap2, nl_arg, nl_type, &ext_nl, flag);
	if (ferror(f)) ret = -1;
	f->flags |= olderr;
	FUNLOCK(f);
	free_ext_nl(ext_nl);
	va_end(ap2);
	return ret;
}

int vfwprintf(FILE *restrict f, const wchar_t *restrict fmt, va_list ap)
{
	return __vfwprintf_chk_impl(f, fmt, ap, 0);
}
