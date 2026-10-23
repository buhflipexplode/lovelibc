#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include "libc.h"

size_t __wcsnrtombs_chk(char *restrict dst, const wchar_t **restrict src, size_t nwc, size_t len, mbstate_t *restrict ps, size_t dstlen)
{
	if (dst && dstlen < len) __chk_fail();
	return wcsnrtombs(dst, src, nwc, len, ps);
}
