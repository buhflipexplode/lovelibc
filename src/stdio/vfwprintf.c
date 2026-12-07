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

#define PRINTF_EXT_WEAK_STUBS
#define PRINTF_EXT_WEAK_WC_STUB
#define PRINTF_EXT_WEAK_QUERY_STUB
#define PRINTF_EXT_WEAK_EXTRACT_STUB
#define PRINTF_CORE_SHARED
#include "printf_ext.h"

static void out(FILE *f, const wchar_t *s, size_t l)
{
	while (l-- && !ferror(f)) fputwc(*s++, f);
}

static void pad(FILE *f, int n, int fl)
{
	if ((fl & LEFT_ADJ) || !n || ferror(f)) return;
	fprintf(f, "%*s", n, "");
}

static int getint(wchar_t **s)
{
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

/*
 * Byte-to-wide stream adapter used when a custom <printf.h> callback (which
 * writes narrow bytes to a FILE *) is invoked from wide vfwprintf().
 */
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
		if (r == (size_t)-2)
			break;
		if (r == 0) {
			wc = L'\0';
			r = 1;
		}
		wbuf[wlen++] = wc;
		if (wlen == sizeof wbuf / sizeof wbuf[0]) {
			out(wa->f, wbuf, wlen);
			if (ferror(wa->f) || (int)wlen > INT_MAX - wa->cnt) {
				wa->err = 1;
				return 0;
			}
			wa->cnt += (int)wlen;
			wlen = 0;
		}
		p += r;
		n -= r;
	}
	if (wlen > 0) {
		out(wa->f, wbuf, wlen);
		if (ferror(wa->f) || (int)wlen > INT_MAX - wa->cnt) {
			wa->err = 1;
			return 0;
		}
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

static enum custom_hook_res try_custom_wc(
	wchar_t **sp, FILE *f, unsigned fl, int i18n, int w, int p, int xp,
	int star_prec, int argpos, va_list *ap, int *nl_type,
	struct printf_ext_slot **ext_nl_p, int *wide_cnt_out)
{
	wchar_t *mod_start = *sp;
	wchar_t *s = mod_start;
	struct printf_info info = {
		.prec = (!f && star_prec) ? -1 : (xp ? p : -1),
		.width = w,
		.alt = !!(fl & ALT_FORM),
		.space = !!(fl & PAD_POS),
		.left = !!(fl & LEFT_ADJ),
		.showsign = !!(fl & MARK_POS),
		.group = !!(fl & GROUPED),
		.i18n = i18n,
		.wide = 1,
		.pad = (!(fl & LEFT_ADJ) && (fl & ZERO_PAD)) ? L'0' : L' ',
	};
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
		.lbf = EOF,
		.cookie = &wa,
		.locale = f ? f->locale : 0,
	};
	int hook_rc = 0;
	enum custom_hook_res res;

	for (;;) {
		unsigned short umask = 0;
		size_t mlen = __printf_match_mod_wc(s, &umask);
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

	if (!*s)
		return CUSTOM_RES_INVAL;
	if ((wint_t)*s == 0 || (wint_t)*s > 0xff) {
		*sp = mod_start;
		return CUSTOM_RES_FALLBACK;
	}

	info.spec = *s;
	res = dispatch_custom_spec((int)*s, &info, f, &wf, argpos, ap,
	                           nl_type, ext_nl_p, &hook_rc);
	if (res == CUSTOM_RES_FALLBACK) {
		*sp = mod_start;
		return CUSTOM_RES_FALLBACK;
	}
	*sp = s + 1;
	if (res == CUSTOM_RES_HANDLED && f) {
		if (wf.wpos > wf.wbase)
			wadapter_write(&wf, 0, 0);
		if (wa.err || !mbsinit(&wa.st) || (f->flags & F_ERR))
			return CUSTOM_RES_ERROR;
		*wide_cnt_out = wa.cnt;
	} else {
		*wide_cnt_out = 0;
	}
	return res;
}

static int wprintf_core(FILE *f, const wchar_t *fmt, va_list *ap, union arg *nl_arg,
                        int *nl_type, struct printf_ext_slot **ext_nl_p, int flag)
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
			if ((unsigned)*s-' '<32 && (FLAGMASK&(1U<<(*s-' '))))
				fl |= 1U<<(*s-' ');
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

		if (custom_on) {
			int wcnt = 0;
			enum custom_hook_res cres = try_custom_wc(
				&s, f, fl, i18n, w, p, xp, star_prec, argpos,
				ap, nl_type, ext_nl_p, &wcnt);
			if (cres == CUSTOM_RES_HANDLED) {
				if (wcnt > INT_MAX - cnt) goto overflow;
				cnt += wcnt;
				l = 0;
				continue;
			}
			if (cres == CUSTOM_RES_SEQ_STOP) return 0;
			if (cres == CUSTOM_RES_INVAL)    goto inval;
			if (cres == CUSTOM_RES_ERROR)    return -1;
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
			if (extract_ext_nl_slot(&(*ext_nl_p)[i], ap) < 0)
				goto inval;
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
