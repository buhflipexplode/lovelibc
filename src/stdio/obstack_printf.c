#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <obstack.h>
#include <stdarg.h>
#include <stdio.h>

int obstack_vprintf(struct obstack *restrict h, const char *restrict fmt, va_list ap)
{
	va_list ap2;
	int n;
	size_t room;

	va_copy(ap2, ap);
	n = vsnprintf(0, 0, fmt, ap2);
	va_end(ap2);

	if (n < 0) return n;
	if (n == INT_MAX) {
		errno = EOVERFLOW;
		return -1;
	}
	if (n == 0) return 0;

	room = h->chunk_limit > h->next_free
		? (size_t)(h->chunk_limit - h->next_free) : 0;
	if (room < (size_t)n + 1) {
		_obstack_newchunk(h, n + 1);
		room = h->chunk_limit > h->next_free
			? (size_t)(h->chunk_limit - h->next_free) : 0;
		if (h->alloc_failed || room < (size_t)n + 1)
			return -1;
	}

	if (vsnprintf(h->next_free, (size_t)n + 1, fmt, ap) < 0)
		return -1;
	h->next_free += n;
	return n;
}

int obstack_printf(struct obstack *restrict h, const char *restrict fmt, ...)
{
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = obstack_vprintf(h, fmt, ap);
	va_end(ap);
	return n;
}

int __obstack_vprintf_chk(struct obstack *restrict h, int flag, const char *restrict fmt, va_list ap)
{
	(void)flag;
	return obstack_vprintf(h, fmt, ap);
}

int __obstack_printf_chk(struct obstack *restrict h, int flag, const char *restrict fmt, ...)
{
	va_list ap;
	int n;
	(void)flag;
	va_start(ap, fmt);
	n = obstack_vprintf(h, fmt, ap);
	va_end(ap);
	return n;
}
