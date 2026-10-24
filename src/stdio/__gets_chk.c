#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "stdio_impl.h"
#include "libc.h"

char *__gets_chk(char *buf, size_t size)
{
	size_t i = 0;
	int c;

	if (!size) __chk_fail();
	FLOCK(stdin);
	while ((c = getc_unlocked(stdin)) != EOF && c != '\n') {
		if (i >= size - 1) {
			FUNLOCK(stdin);
			__chk_fail();
		}
		buf[i++] = c;
	}
	buf[i] = 0;
	if (c != '\n' && (!feof(stdin) || !i)) buf = 0;
	FUNLOCK(stdin);
	return buf;
}
