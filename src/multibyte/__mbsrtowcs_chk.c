#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

size_t __mbsrtowcs_chk(wchar_t *restrict dst, const char **restrict src, size_t len, mbstate_t *restrict ps, size_t dstlen)
{
	if (dst && dstlen < len) __chk_fail();
	return mbsrtowcs(dst, src, len, ps);
}
