#include <printf.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "libc.h"

weak hidden int __printf_custom_enabled(void)
{
	return 0;
}

__attribute__((__weak__))
size_t __printf_match_mod_mb(const char *, unsigned short *);

__attribute__((__weak__))
int __printf_spec_query(int, const struct printf_info *, size_t, int *, int *,
                        printf_function **);

#define SIZE_FLAG(T) \
	(sizeof(T) > sizeof(unsigned long) ? PA_FLAG_LONG_LONG : \
	 sizeof(T) > sizeof(unsigned int) ? PA_FLAG_LONG : 0)

enum fmt_mod {
	MOD_NONE = 0,
	MOD_HH, MOD_H, MOD_L, MOD_LL,
	MOD_LD, MOD_Q, MOD_J, MOD_Z, MOD_T
};

static size_t parse_pos(const char **pp)
{
	const char *p = *pp;
	size_t val = 0;

	if ((unsigned)(*p - '0') >= 10U)
		return 0;
	while ((unsigned)(*p - '0') < 10U) {
		unsigned d = (unsigned)(*p - '0');
		if (val > (SIZE_MAX - d) / 10)
			val = SIZE_MAX;
		else
			val = val * 10 + d;
		p++;
	}
	if (*p == '$' && val > 0) {
		*pp = p + 1;
		return val;
	}
	return 0;
}

static void record_arg(size_t idx_1based, int type, size_t n, int *argtypes, size_t *max_arg)
{
	if (idx_1based == 0)
		return;
	if (n && idx_1based - 1 < n)
		argtypes[idx_1based - 1] = type;
	if (idx_1based > *max_arg)
		*max_arg = idx_1based;
}

static int parse_c23_w_mod(const char **pp, enum fmt_mod *mod_out,
                           struct printf_info *info)
{
	const char *p = *pp;
	int fast = 0;
	size_t sz;

	if (*p != 'w')
		return 0;
	p++;
	if (*p == 'f') {
		fast = 1;
		p++;
	}
	if (p[0] == '8' && (unsigned)(p[1] - '0') >= 10U) {
		p += 1;
		sz = fast ? sizeof(int_fast8_t) : sizeof(int8_t);
	} else if (p[0] == '1' && p[1] == '6' && (unsigned)(p[2] - '0') >= 10U) {
		p += 2;
		sz = fast ? sizeof(int_fast16_t) : sizeof(int16_t);
	} else if (p[0] == '3' && p[1] == '2' && (unsigned)(p[2] - '0') >= 10U) {
		p += 2;
		sz = fast ? sizeof(int_fast32_t) : sizeof(int32_t);
	} else if (p[0] == '6' && p[1] == '4' && (unsigned)(p[2] - '0') >= 10U) {
		p += 2;
		sz = fast ? sizeof(int_fast64_t) : sizeof(int64_t);
	} else {
		return 0;
	}

	*pp = p;
	if (sz == sizeof(signed char)) {
		*mod_out = MOD_HH;
		info->is_char = 1;
	} else if (sz == sizeof(short)) {
		*mod_out = MOD_H;
		info->is_short = 1;
	} else if (sz == sizeof(int)) {
		*mod_out = MOD_NONE;
	} else if (sz == sizeof(long)) {
		*mod_out = MOD_L;
		info->is_long = 1;
	} else {
		*mod_out = MOD_LL;
		info->is_long_double = 1;
	}
	return 1;
}

size_t parse_printf_format(const char *restrict fmt, size_t n, int *restrict argtypes)
{
	const char *p = fmt;
	size_t seq_idx = 0;
	size_t max_arg = 0;
	int custom_on = __printf_custom_enabled();

	while (*p) {
		size_t pos_arg;
		enum fmt_mod mod = MOD_NONE;
		int type = -1;
		struct printf_info info = {0};
		int zero = 0;

		info.prec = -1;
		info.pad = ' ';

		if (*p != '%') {
			p++;
			continue;
		}
		p++;
		if (!*p)
			break;
		if (*p == '%') {
			p++;
			continue;
		}

		pos_arg = parse_pos(&p);

		for (;; p++) {
			if (*p == '#') info.alt = 1;
			else if (*p == '0') zero = 1;
			else if (*p == '-') info.left = 1;
			else if (*p == ' ') info.space = 1;
			else if (*p == '+') info.showsign = 1;
			else if (*p == '\'') info.group = 1;
			else if (*p == 'I') info.i18n = 1;
			else break;
		}
		info.pad = (!info.left && zero) ? '0' : ' ';

		if (*p == '*') {
			size_t wpos;
			p++;
			wpos = parse_pos(&p);
			if (wpos > 0) {
				record_arg(wpos, PA_INT, n, argtypes, &max_arg);
			} else {
				record_arg(++seq_idx, PA_INT, n, argtypes, &max_arg);
			}
			info.width = 0;
		} else {
			int w = 0;
			while ((unsigned)(*p - '0') < 10U) {
				int d = *p - '0';
				if (w <= (INT_MAX - d) / 10)
					w = w * 10 + d;
				else
					w = INT_MAX;
				p++;
			}
			info.width = w;
		}

		if (*p == '.') {
			p++;
			if (*p == '*') {
				size_t ppos;
				p++;
				ppos = parse_pos(&p);
				if (ppos > 0) {
					record_arg(ppos, PA_INT, n, argtypes, &max_arg);
				} else {
					record_arg(++seq_idx, PA_INT, n, argtypes, &max_arg);
				}
				info.prec = -1;
			} else {
				int pr = 0;
				while ((unsigned)(*p - '0') < 10U) {
					int d = *p - '0';
					if (pr <= (INT_MAX - d) / 10)
						pr = pr * 10 + d;
					else
						pr = INT_MAX;
					p++;
				}
				info.prec = pr;
			}
		}

		for (;;) {
			if (custom_on && __printf_match_mod_mb) {
				unsigned short umask = 0;
				size_t mlen = __printf_match_mod_mb(p, &umask);
				if (mlen > 0) {
					info.user |= umask;
					p += mlen;
					continue;
				}
			}
			if (*p == 'h') {
				p++;
				if (*p == 'h') { p++; mod = MOD_HH; info.is_char = 1; }
				else { mod = MOD_H; info.is_short = 1; }
			} else if (*p == 'l') {
				p++;
				if (*p == 'l') { p++; mod = MOD_LL; info.is_long_double = 1; }
				else { mod = MOD_L; info.is_long = 1; }
			} else if (*p == 'L') {
				p++; mod = MOD_LD; info.is_long_double = 1;
			} else if (*p == 'q' && p[1] && strchr("diouxXbBn", p[1])) {
				p++; mod = MOD_Q; info.is_long_double = 1;
			} else if (*p == 'j') {
				p++; mod = MOD_J;
				if (sizeof(intmax_t) > sizeof(long)) info.is_long_double = 1;
				else info.is_long = 1;
			} else if (*p == 'z' || (*p == 'Z' && p[1] && strchr("diouxXbBn", p[1]))) {
				p++; mod = MOD_Z;
				if (sizeof(size_t) > sizeof(long)) info.is_long_double = 1;
				else info.is_long = 1;
			} else if (*p == 't') {
				p++; mod = MOD_T;
				if (sizeof(ptrdiff_t) > sizeof(long)) info.is_long_double = 1;
				else info.is_long = 1;
			} else if (*p == 'w' && parse_c23_w_mod(&p, &mod, &info)) {
				continue;
			} else {
				break;
			}
		}

		if (!*p)
			break;

		if (custom_on && __printf_spec_query) {
			int tmp_types[32];
			int tmp_sizes[32];
			int *qtypes = tmp_types;
			int *qsizes = tmp_sizes;
			int ndata;
			info.spec = (unsigned char)*p;
			ndata = __printf_spec_query((unsigned char)*p, &info, 32,
			                            qtypes, qsizes, NULL);
			if (ndata > 32) {
				int *dyn_t = malloc((size_t)ndata * sizeof(int));
				int *dyn_s = malloc((size_t)ndata * sizeof(int));
				if (dyn_t && dyn_s) {
					qtypes = dyn_t;
					qsizes = dyn_s;
					ndata = __printf_spec_query((unsigned char)*p, &info,
					                            (size_t)ndata, qtypes, qsizes, NULL);
				} else {
					free(dyn_t);
					free(dyn_s);
					ndata = 32;
				}
			}
			if (ndata >= 0) {
				int i;
				int limit = (qtypes == tmp_types && ndata > 32) ? 32 : ndata;
				p++;
				for (i = 0; i < limit; i++) {
					if (pos_arg > 0)
						record_arg(pos_arg + (size_t)i, qtypes[i], n, argtypes, &max_arg);
					else
						record_arg(++seq_idx, qtypes[i], n, argtypes, &max_arg);
				}
				if (qtypes != tmp_types) {
					free(qtypes);
					free(qsizes);
				}
				continue;
			}
		}

		switch (*p++) {
		case 'd': case 'i': case 'o': case 'u':
		case 'x': case 'X': case 'b': case 'B':
			switch (mod) {
			case MOD_HH: type = PA_CHAR; break;
			case MOD_H:  type = PA_INT | PA_FLAG_SHORT; break;
			case MOD_L:  type = PA_INT | PA_FLAG_LONG; break;
			case MOD_LL: type = PA_INT | (LONG_MAX == LLONG_MAX ? PA_FLAG_LONG : PA_FLAG_LONG_LONG); break;
			case MOD_LD:
			case MOD_Q:  type = PA_INT | (LONG_MAX != LLONG_MAX ? PA_FLAG_LONG_LONG : 0); break;
			case MOD_J:  type = PA_INT | SIZE_FLAG(intmax_t); break;
			case MOD_Z:  type = PA_INT | SIZE_FLAG(size_t); break;
			case MOD_T:  type = PA_INT | SIZE_FLAG(ptrdiff_t); break;
			default:     type = PA_INT; break;
			}
			break;
		case 'e': case 'E': case 'f': case 'F':
		case 'g': case 'G': case 'a': case 'A':
			type = PA_DOUBLE | (mod == MOD_LD ? PA_FLAG_LONG_DOUBLE : 0);
			break;
		case 'c':
			type = PA_CHAR;
			break;
		case 'C':
			type = PA_WCHAR;
			break;
		case 's':
			type = PA_STRING;
			break;
		case 'S':
			type = PA_WSTRING;
			break;
		case 'p':
			type = PA_POINTER;
			break;
		case 'n':
			type = PA_INT | PA_FLAG_PTR;
			break;
		case 'm':
		case '%':
		default:
			type = -1;
			break;
		}

		if (type >= 0) {
			if (pos_arg > 0)
				record_arg(pos_arg, type, n, argtypes, &max_arg);
			else
				record_arg(++seq_idx, type, n, argtypes, &max_arg);
		}
	}

	return max_arg;
}
