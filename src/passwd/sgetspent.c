#define _GNU_SOURCE
#include "pwf.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>

int sgetspent_r(const char *s, struct spwd *sp, char *buf, size_t size, struct spwd **res)
{
	if (!res)
		return errno = EINVAL;
	*res = 0;
	if (!s || !sp || (!buf && size))
		return errno = EINVAL;

	size_t len = strlen(s);
	if (len + 2 > size)
		return errno = ERANGE;
	memcpy(buf, s, len);
	if (len == 0 || buf[len - 1] != '\n')
		buf[len++] = '\n';
	buf[len] = 0;

	if (__parsespent(buf, sp) < 0)
		return errno = EINVAL;
	*res = sp;
	return 0;
}

/* Non-reentrant wrapper backed by a growable static buffer per API contract. */
struct spwd *sgetspent(const char *s)
{
	static char *line;
	static size_t cap;
	static struct spwd sp;
	struct spwd *res = 0;

	if (!s) {
		errno = EINVAL;
		return 0;
	}
	size_t need = strlen(s) + 2;
	if (need > cap) {
		char *p = realloc(line, need);
		if (!p) {
			errno = ENOMEM;
			return 0;
		}
		line = p;
		cap = need;
	}
	return sgetspent_r(s, &sp, line, cap, &res) == 0 ? res : 0;
}
