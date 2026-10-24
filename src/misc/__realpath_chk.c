#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdlib.h>
#include <limits.h>
#include <string.h>
#include "libc.h"

char *__realpath_chk(const char *restrict path, char *restrict resolved, size_t resolvedlen)
{
#ifdef PATH_MAX
	if (resolvedlen < PATH_MAX) __chk_fail();
	return realpath(path, resolved);
#else
	char *res = realpath(path, 0);
	if (!res) return 0;
	size_t len = strlen(res) + 1;
	if (len > resolvedlen) {
		free(res);
		__chk_fail();
	}
	if (resolved) {
		memcpy(resolved, res, len);
		free(res);
		return resolved;
	}
	return res;
#endif
}
