#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <wchar.h>
#include <stdarg.h>

int __vswprintf_chk(wchar_t *restrict, size_t, int, size_t, const wchar_t *restrict, va_list);

int __swprintf_chk(wchar_t *restrict s, size_t maxlen, int flag, size_t slen, const wchar_t *restrict format, ...)
{
	int ret;
	va_list ap;
	va_start(ap, format);
	ret = __vswprintf_chk(s, maxlen, flag, slen, format, ap);
	va_end(ap);
	return ret;
}
