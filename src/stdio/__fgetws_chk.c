#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "stdio_impl.h"
#include <wchar.h>
#include "libc.h"

wint_t __fgetwc_unlocked(FILE *);

/*
 * Read at most min(n - 1, size) wide chars so n > size only traps when the
 * input line (plus NUL) actually exceeds `size` elements.
 */
static wchar_t *fgetws_chk_core(wchar_t *restrict buf, size_t size, int n, FILE *restrict fp, int locked)
{
	if (n <= 0) return 0;
	if (n == 1) {
		if (!size) __chk_fail();
		*buf = 0;
		return 0;
	}
	int need_unlock = (locked && fp->lock >= 0) ? __lockfile(fp) : 0;
	if (!size) {
		wint_t c = __fgetwc_unlocked(fp);
		if (need_unlock) __unlockfile(fp);
		if (c != WEOF) __chk_fail();
		return 0;
	}
	size_t limit = ((size_t)n - 1 < size) ? (size_t)n - 1 : size;
	size_t cnt = 0;
	while (cnt < limit) {
		wint_t c = __fgetwc_unlocked(fp);
		if (c == WEOF) break;
		buf[cnt++] = c;
		if (c == L'\n') break;
	}
	int err = ferror(fp);
	if (need_unlock) __unlockfile(fp);
	if (cnt >= size) __chk_fail();
	if (err || cnt == 0) return 0;
	buf[cnt] = 0;
	return buf;
}

wchar_t *__fgetws_chk(wchar_t *restrict buf, size_t size, int n, FILE *restrict fp)
{
	return fgetws_chk_core(buf, size, n, fp, 1);
}

wchar_t *__fgetws_unlocked_chk(wchar_t *restrict buf, size_t size, int n, FILE *restrict fp)
{
	return fgetws_chk_core(buf, size, n, fp, 0);
}
