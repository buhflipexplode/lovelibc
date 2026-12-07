#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "stdio_impl.h"
#include "libc.h"

/*
 * Read at most min(n - 1, size) bytes so a runtime n > size is permitted when
 * the input line (plus NUL) fits in `size`, trapping before writing past `buf`.
 */
static char *fgets_chk_core(char *restrict buf, size_t size, int n, FILE *restrict fp, int locked)
{
	if (n <= 0) return 0;
	int need_unlock = (locked && fp->lock >= 0) ? __lockfile(fp) : 0;
	if (n == 1) {
		fp->mode |= fp->mode - 1;
		if (need_unlock) __unlockfile(fp);
		if (!size) __chk_fail();
		*buf = 0;
		return buf;
	}
	if (!size) {
		int c = getc_unlocked(fp);
		if (need_unlock) __unlockfile(fp);
		if (c != EOF) __chk_fail();
		return 0;
	}
	size_t limit = ((size_t)n - 1 < size) ? (size_t)n - 1 : size;
	size_t cnt = 0;
	while (cnt < limit) {
		int c = getc_unlocked(fp);
		if (c == EOF) {
			if (cnt == 0 || !feof(fp)) {
				if (need_unlock) __unlockfile(fp);
				return 0;
			}
			break;
		}
		buf[cnt++] = c;
		if (c == '\n') break;
	}
	int err = ferror(fp);
	if (need_unlock) __unlockfile(fp);
	if (cnt >= size) __chk_fail();
	if (err || cnt == 0) return 0;
	buf[cnt] = 0;
	return buf;
}

char *__fgets_chk(char *restrict buf, size_t size, int n, FILE *restrict fp)
{
	return fgets_chk_core(buf, size, n, fp, 1);
}

char *__fgets_unlocked_chk(char *restrict buf, size_t size, int n, FILE *restrict fp)
{
	return fgets_chk_core(buf, size, n, fp, 0);
}
