#ifndef LOVELIBC_PRINTF_EXT_H
#define LOVELIBC_PRINTF_EXT_H

#include <ctype.h>
#include <inttypes.h>
#include <limits.h>
#include <printf.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "libc.h"

/*
 * Internal interface between printf_core / wprintf_core / parse_printf_format
 * and the optional <printf.h> custom specifier registry (printf_register.c).
 *
 * Static-linking & hot-path design:
 * - Consumer TUs define weak hidden no-op stubs (via PRINTF_EXT_WEAK_STUBS)
 *   so static binaries that never call register_printf_* do not pull
 *   printf_register.o from libc.a and emit zero GOT/PLT relocations.
 * - When printf_register.o IS linked (always in libc.so, or on demand in
 *   libc.a), __printf_custom_enabled() performs a single relaxed/acquire load
 *   of an atomic active flag, bypassing modifier pre-scanning and lock
 *   acquisition on the 99.99% of calls where no custom hooks are registered.
 */

#define PRINTF_EXT_INLINE_ARGS 16
#define PRINTF_EXT_SLOT_BYTES  32
#define PRINTF_HOOK_FALLBACK   (-2)

hidden int __printf_custom_enabled(void);
hidden size_t __printf_match_mod_mb(const char *s, unsigned short *mask);
hidden size_t __printf_match_mod_wc(const wchar_t *s, unsigned short *mask);
hidden int __printf_spec_query(int spec, const struct printf_info *info,
                               size_t n, int *argtypes, int *sizes,
                               printf_function **func_out);
hidden int __printf_extract_arg(int argtype, va_list *ap, void *dst);

#ifdef PRINTF_EXT_WEAK_STUBS
weak hidden int __printf_custom_enabled(void)
{
	return 0;
}
#endif

#ifdef PRINTF_EXT_WEAK_MB_STUB
weak hidden size_t __printf_match_mod_mb(const char *s, unsigned short *mask)
{
	(void)s;
	*mask = 0;
	return 0;
}
#endif

#ifdef PRINTF_EXT_WEAK_WC_STUB
weak hidden size_t __printf_match_mod_wc(const wchar_t *s, unsigned short *mask)
{
	(void)s;
	*mask = 0;
	return 0;
}
#endif

#ifdef PRINTF_EXT_WEAK_QUERY_STUB
weak hidden int __printf_spec_query(int spec, const struct printf_info *info,
                                    size_t n, int *argtypes, int *sizes,
                                    printf_function **func_out)
{
	(void)spec;
	(void)info;
	(void)n;
	(void)argtypes;
	(void)sizes;
	(void)func_out;
	return -1;
}
#endif

#ifdef PRINTF_EXT_WEAK_EXTRACT_STUB
weak hidden int __printf_extract_arg(int argtype, va_list *ap, void *dst)
{
	(void)argtype;
	(void)ap;
	(void)dst;
	return -1;
}
#endif

#ifdef PRINTF_CORE_SHARED

/*
 * Format flag bitmask: all standard modifier flags ('#', '0', '-', ' ', '+', '\'')
 * lie within 31 ASCII codepoints above ' ', allowing a single 32-bit mask test.
 */
#define ALT_FORM   (1U << ('#' - ' '))
#define ZERO_PAD   (1U << ('0' - ' '))
#define LEFT_ADJ   (1U << ('-' - ' '))
#define PAD_POS    (1U << (' ' - ' '))
#define MARK_POS   (1U << ('+' - ' '))
#define GROUPED    (1U << ('\'' - ' '))

#define FLAGMASK   (ALT_FORM | ZERO_PAD | LEFT_ADJ | PAD_POS | MARK_POS | GROUPED)

/*
 * Length-modifier + conversion-specifier DFA states.
 * States < STOP are prefix states (0 = BARE .. JPRE); states > STOP are
 * terminal argument types to pop from va_list (or NOARG for %m).
 */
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

#define S(x) [(x) - 'A']

static const unsigned char states[]['z' - 'A' + 1] = {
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
	}, { /* 6: z- or t-prefixed (same width on all supported targets) */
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

#define OOB(x) ((unsigned)(x) - 'A' > 'z' - 'A')

union arg {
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

/* Maps C23 %wN / %wfN byte size to the corresponding DFA prefix state. */
static inline int w_state_for_size(size_t sz)
{
	if (sz == sizeof(signed char)) return HHPRE;
	if (sz == sizeof(short))       return HPRE;
	if (sz == sizeof(int))         return BARE;
	if (sz == sizeof(long))        return LPRE;
	return LLPRE;
}

/* Storage for positional (%N$) arguments claimed by custom <printf.h> hooks. */
struct printf_ext_slot {
	int pa_type;
	int size;
	void *ptr;
	union {
		long double ld;
		long long ll;
		void *p;
		unsigned char buf[PRINTF_EXT_SLOT_BYTES];
	} inline_buf;
};

/*
 * If a custom positional hook returns -2 (fallback to standard formatting),
 * convert its already-extracted PA_* value slot back into a union arg.
 */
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
	if (!ext_nl)
		return;
	for (int i = 1; i <= NL_ARGMAX; i++) {
		if (ext_nl[i].ptr && ext_nl[i].ptr != ext_nl[i].inline_buf.buf)
			free(ext_nl[i].ptr);
	}
	free(ext_nl);
}

static int extract_ext_nl_slot(struct printf_ext_slot *es, va_list *ap)
{
	size_t sz = es->size > (int)sizeof(es->inline_buf)
		? (size_t)es->size : sizeof(es->inline_buf);
	void *dst = (es->size > (int)sizeof(es->inline_buf))
		? calloc(1, sz)
		: memset(es->inline_buf.buf, 0, sizeof(es->inline_buf));

	if (!dst || __printf_extract_arg(es->pa_type, ap, dst) < 0) {
		if (dst && dst != es->inline_buf.buf)
			free(dst);
		return -1;
	}
	es->ptr = dst;
	return 0;
}

enum custom_hook_res {
	CUSTOM_RES_FALLBACK = 0, /* Not registered or hook returned -2; use built-in DFA */
	CUSTOM_RES_HANDLED  = 1, /* Directive handled; add *out_count to cnt */
	CUSTOM_RES_SEQ_STOP = 2, /* Dry-run sequential arg encountered; return 0 from core */
	CUSTOM_RES_INVAL    = 3, /* Invalid format / arg index -> EINVAL */
	CUSTOM_RES_ERROR    = 4  /* Allocation or stream failure -> -1 */
};

/*
 * Executes a registered custom specifier query + callback if one matches `spec`.
 * For user-defined types (base >= PA_LAST without PA_FLAG_PTR), <printf.h>
 * expects args[k] to point to a void* pointing to the extracted value buffer.
 */
static enum custom_hook_res dispatch_custom_spec(
	int spec, const struct printf_info *info, FILE *dry_check_f,
	FILE *hook_stream, int argpos, va_list *ap, int *nl_type,
	struct printf_ext_slot **ext_nl_p, int *hook_rc_out)
{
	int qtypes_buf[PRINTF_EXT_INLINE_ARGS], qsizes_buf[PRINTF_EXT_INLINE_ARGS];
	int *qtypes = qtypes_buf, *qsizes = qsizes_buf;
	printf_function *cfunc = NULL;
	int ndata;

	ndata = __printf_spec_query(spec, info, PRINTF_EXT_INLINE_ARGS,
	                            qtypes, qsizes, &cfunc);
	if (ndata > PRINTF_EXT_INLINE_ARGS) {
		int *dt = malloc((size_t)ndata * sizeof(int));
		int *ds = malloc((size_t)ndata * sizeof(int));
		if (!dt || !ds) {
			free(dt);
			free(ds);
			return CUSTOM_RES_ERROR;
		}
		qtypes = dt;
		qsizes = ds;
		ndata = __printf_spec_query(spec, info, (size_t)ndata,
		                            qtypes, qsizes, &cfunc);
	}
	if (ndata < 0) {
		if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
		return CUSTOM_RES_FALLBACK;
	}

	/* Pass 1 (f == NULL): record positional slot types or stop on sequential args. */
	if (!dry_check_f) {
		enum custom_hook_res res = CUSTOM_RES_HANDLED;
		if (argpos >= 0) {
			if (ndata == 0 || argpos + ndata - 1 > NL_ARGMAX) {
				res = CUSTOM_RES_INVAL;
			} else {
				if (!*ext_nl_p)
					*ext_nl_p = calloc(NL_ARGMAX + 1, sizeof(**ext_nl_p));
				if (!*ext_nl_p) {
					res = CUSTOM_RES_ERROR;
				} else {
					for (int k = 0; k < ndata; k++) {
						nl_type[argpos + k] = CUSTOM_NL_ARG;
						(*ext_nl_p)[argpos + k].pa_type = qtypes[k];
						(*ext_nl_p)[argpos + k].size = qsizes[k];
					}
				}
			}
		} else if (ndata > 0) {
			res = CUSTOM_RES_SEQ_STOP;
		}
		if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
		*hook_rc_out = 0;
		return res;
	}

	/* Pass 2 (f != NULL): marshal arguments and invoke the registered callback. */
	{
		typedef struct {
			union {
				long double ld;
				long long ll;
				void *p;
				unsigned char buf[PRINTF_EXT_SLOT_BYTES];
			} u;
		} inline_slot;
		void *ptrs_storage[PRINTF_EXT_INLINE_ARGS];
		void **slot_ptrs = ptrs_storage;
		const void *ptrs_buf[PRINTF_EXT_INLINE_ARGS];
		const void **arg_ptrs = ptrs_buf;
		inline_slot vals_buf[PRINTF_EXT_INLINE_ARGS];
		void *heap_vals[PRINTF_EXT_INLINE_ARGS];
		void **heap_ptrs = heap_vals;
		int cr, extract_err = 0;
		va_list ap_saved;

		if (ndata > PRINTF_EXT_INLINE_ARGS) {
			arg_ptrs = malloc((size_t)ndata * sizeof(*arg_ptrs));
			slot_ptrs = malloc((size_t)ndata * sizeof(*slot_ptrs));
			heap_ptrs = calloc((size_t)ndata, sizeof(*heap_ptrs));
			if (!arg_ptrs || !slot_ptrs || !heap_ptrs) {
				free((void *)arg_ptrs);
				free(slot_ptrs);
				free(heap_ptrs);
				if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
				return CUSTOM_RES_ERROR;
			}
		} else if (ndata > 0) {
			memset(heap_ptrs, 0, (size_t)ndata * sizeof(*heap_ptrs));
		}

		if (argpos >= 0) {
			if (ndata == 0 || argpos + ndata - 1 > NL_ARGMAX || !*ext_nl_p) {
				if (arg_ptrs != ptrs_buf) {
					free((void *)arg_ptrs);
					free(slot_ptrs);
					free(heap_ptrs);
				}
				if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
				return CUSTOM_RES_INVAL;
			}
			for (int k = 0; k < ndata; k++) {
				int qt = qtypes[k];
				if (((qt & ~PA_FLAG_MASK) >= PA_LAST) && !(qt & PA_FLAG_PTR))
					arg_ptrs[k] = &(*ext_nl_p)[argpos + k].ptr;
				else
					arg_ptrs[k] = (*ext_nl_p)[argpos + k].ptr;
			}
		} else if (ndata > 0) {
			va_copy(ap_saved, *ap);
			for (int k = 0; k < ndata; k++) {
				size_t sz = qsizes[k] > 0 ? (size_t)qsizes[k] : 0;
				void *dst;
				if (sz > sizeof(vals_buf[0]) || k >= PRINTF_EXT_INLINE_ARGS) {
					size_t asz = sz > sizeof(vals_buf[0]) ? sz : sizeof(vals_buf[0]);
					dst = calloc(1, asz);
					heap_ptrs[k] = dst;
				} else {
					memset(&vals_buf[k], 0, sizeof(vals_buf[k]));
					dst = vals_buf[k].u.buf;
				}
				if (!dst || __printf_extract_arg(qtypes[k], ap, dst) < 0) {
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
			for (int k = 0; k < ndata; k++)
				free(heap_ptrs[k]);
			if (arg_ptrs != ptrs_buf) {
				free((void *)arg_ptrs);
				free(slot_ptrs);
				free(heap_ptrs);
			}
			if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }
			if (argpos < 0 && ndata > 0)
				va_end(ap_saved);
			return CUSTOM_RES_INVAL;
		}

		cr = cfunc(hook_stream, info, arg_ptrs);

		for (int k = 0; k < ndata; k++)
			free(heap_ptrs[k]);
		if (arg_ptrs != ptrs_buf) {
			free((void *)arg_ptrs);
			free(slot_ptrs);
			free(heap_ptrs);
		}
		if (qtypes != qtypes_buf) { free(qtypes); free(qsizes); }

		if (cr == PRINTF_HOOK_FALLBACK) {
			if (argpos < 0 && ndata > 0) {
				va_end(*ap);
				va_copy(*ap, ap_saved);
				va_end(ap_saved);
			}
			return CUSTOM_RES_FALLBACK;
		}
		if (argpos < 0 && ndata > 0)
			va_end(ap_saved);
		if (cr < 0)
			return CUSTOM_RES_ERROR;
		*hook_rc_out = cr;
		return CUSTOM_RES_HANDLED;
	}
}

#endif /* PRINTF_CORE_SHARED */

#endif /* LOVELIBC_PRINTF_EXT_H */
