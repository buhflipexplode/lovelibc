#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

size_t __mbsnrtowcs_chk(wchar_t *restrict dst, const char **restrict src, size_t nmc, size_t len, mbstate_t *restrict ps, size_t dstlen)
{
	if (dst && dstlen < len) __chk_fail();
	return mbsnrtowcs(dst, src, nmc, len, ps);
}
