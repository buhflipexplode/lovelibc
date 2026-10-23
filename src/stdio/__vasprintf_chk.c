#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <stdlib.h>
#include "stdio_chk.h"

int __vasprintf_chk(char **restrict result_ptr, int flag, const char *restrict format, va_list ap)
{
	va_list ap2;
	va_copy(ap2, ap);
	int l = __vsnprintf_chk_impl(0, 0, format, ap2, flag);
	va_end(ap2);

	*result_ptr = 0;
	if (l < 0 || !(*result_ptr = malloc(l + 1U))) return -1;
	return __vsnprintf_chk_impl(*result_ptr, l + 1U, format, ap, flag);
}
