#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <errno.h>
#include <limits.h>
#include <obstack.h>
#include <stdarg.h>
#include <stdio.h>
#include "stdio_chk.h"

static size_t chunk_avail(const struct obstack *h)
{
	return h->chunk_limit > h->next_free
		? (size_t)(h->chunk_limit - h->next_free) : 0;
}

static int obstack_vprintf_core(struct obstack *restrict h,
                                const char *restrict fmt, va_list ap, int flag)
{
	va_list ap2;
	int n;

	va_copy(ap2, ap);
	n = __vsnprintf_chk_impl(0, 0, fmt, ap2, 0);
	va_end(ap2);

	if (n < 0) return n;
	if (n == INT_MAX) {
		errno = EOVERFLOW;
		return -1;
	}
	if (n == 0) {
		/* Still validate %n read-only invariant if flag > 0 on empty output. */
		if (flag > 0 && __vsnprintf_chk_impl(0, 0, fmt, ap, flag) < 0)
			return -1;
		return 0;
	}

	if (chunk_avail(h) < (size_t)n + 1) {
		_obstack_newchunk(h, n + 1);
		if (h->alloc_failed || chunk_avail(h) < (size_t)n + 1)
			return -1;
	}

	if (__vsnprintf_chk_impl(h->next_free, (size_t)n + 1, fmt, ap, flag) < 0)
		return -1;
	h->next_free += n;
	return n;
}

int obstack_vprintf(struct obstack *restrict h, const char *restrict fmt, va_list ap)
{
	return obstack_vprintf_core(h, fmt, ap, 0);
}

int obstack_printf(struct obstack *restrict h, const char *restrict fmt, ...)
{
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = obstack_vprintf_core(h, fmt, ap, 0);
	va_end(ap);
	return n;
}

int __obstack_vprintf_chk(struct obstack *restrict h, int flag,
                          const char *restrict fmt, va_list ap)
{
	return obstack_vprintf_core(h, fmt, ap, flag);
}

int __obstack_printf_chk(struct obstack *restrict h, int flag,
                         const char *restrict fmt, ...)
{
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = obstack_vprintf_core(h, fmt, ap, flag);
	va_end(ap);
	return n;
}
