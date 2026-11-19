#include <printf.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>

#define SIZE_FLAG(T) \
	(sizeof(T) > sizeof(unsigned long) ? PA_FLAG_LONG_LONG : \
	 sizeof(T) > sizeof(unsigned int) ? PA_FLAG_LONG : 0)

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

size_t parse_printf_format(const char *restrict fmt, size_t n, int *restrict argtypes)
{
	const char *p = fmt;
	size_t seq_idx = 0;
	size_t max_arg = 0;

	while (*p) {
		size_t pos_arg;
		int mod = 0;
		int type = -1;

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

		while (*p == '#' || *p == '0' || *p == '-' || *p == ' ' ||
		       *p == '+' || *p == '\'' || *p == 'I')
			p++;

		if (*p == '*') {
			size_t wpos;
			p++;
			wpos = parse_pos(&p);
			if (wpos > 0) {
				record_arg(wpos, PA_INT, n, argtypes, &max_arg);
			} else {
				record_arg(++seq_idx, PA_INT, n, argtypes, &max_arg);
			}
		} else {
			while ((unsigned)(*p - '0') < 10U)
				p++;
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
			} else {
				while ((unsigned)(*p - '0') < 10U)
					p++;
			}
		}

		enum {
			MOD_NONE = 0,
			MOD_HH, MOD_H, MOD_L, MOD_LL,
			MOD_LD, MOD_Q, MOD_J, MOD_Z, MOD_T
		};
		if (*p == 'h') {
			p++;
			if (*p == 'h') { p++; mod = MOD_HH; }
			else mod = MOD_H;
		} else if (*p == 'l') {
			p++;
			if (*p == 'l') { p++; mod = MOD_LL; }
			else mod = MOD_L;
		} else if (*p == 'L') {
			p++; mod = MOD_LD;
		} else if (*p == 'q') {
			p++; mod = MOD_Q;
		} else if (*p == 'j') {
			p++; mod = MOD_J;
		} else if (*p == 'z' || *p == 'Z') {
			p++; mod = MOD_Z;
		} else if (*p == 't') {
			p++; mod = MOD_T;
		}

		if (!*p)
			break;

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
