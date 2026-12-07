#include "stdio_impl.h"
#include "intscan.h"
#include "shgetc.h"
#include <inttypes.h>
#include <limits.h>
#include <wctype.h>
#include <wchar.h>
#include <locale.h>

/* This read function heavily cheats. It knows:
 *  (1) len will always be 1
 *  (2) non-ascii characters don't matter */

static size_t do_read(FILE *f, unsigned char *buf, size_t len)
{
	size_t i;
	const wchar_t *wcs = f->cookie;

	if (!wcs[0]) wcs=L"@";
	for (i=0; i<f->buf_size && wcs[i]; i++)
		f->buf[i] = wcs[i] < 128 ? wcs[i] : '@';
	f->rpos = f->buf;
	f->rend = f->buf + i;
	f->cookie = (void *)(wcs+i);

	if (i && len) {
		*buf = *f->rpos++;
		return 1;
	}
	return 0;
}

static unsigned long long wcstox(const wchar_t *s, wchar_t **p, int base,
	unsigned long long lim, int c23)
{
	wchar_t *t = (wchar_t *)s;
	unsigned char buf[64];
	FILE f = {0};
	f.flags = 0;
	f.rpos = f.rend = f.buf = buf + 4;
	f.buf_size = sizeof buf - 4;
	f.lock = -1;
	f.read = do_read;
	while (iswspace(*t)) t++;
	f.cookie = (void *)t;
	shlim(&f, 0);
	unsigned long long y = c23
		? __intscan_c23(&f, base, 1, lim)
		: __intscan(&f, base, 1, lim);
	if (p) {
		size_t cnt = shcnt(&f);
		*p = cnt ? t + cnt : (wchar_t *)s;
	}
	return y;
}

unsigned long long wcstoull(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstox(s, p, base, ULLONG_MAX, 0);
}

long long wcstoll(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstox(s, p, base, LLONG_MIN, 0);
}

unsigned long wcstoul(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstox(s, p, base, ULONG_MAX, 0);
}

long wcstol(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstox(s, p, base, 0UL + LONG_MIN, 0);
}

intmax_t wcstoimax(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstoll(s, p, base);
}

uintmax_t wcstoumax(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstoull(s, p, base);
}

/* C23 0b/0B binary-prefix entry points (__isoc23_wcsto* ABI family) */
unsigned long long __isoc23_wcstoull(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstox(s, p, base, ULLONG_MAX, 1);
}

long long __isoc23_wcstoll(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstox(s, p, base, LLONG_MIN, 1);
}

unsigned long __isoc23_wcstoul(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstox(s, p, base, ULONG_MAX, 1);
}

long __isoc23_wcstol(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return wcstox(s, p, base, 0UL + LONG_MIN, 1);
}

intmax_t __isoc23_wcstoimax(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return __isoc23_wcstoll(s, p, base);
}

uintmax_t __isoc23_wcstoumax(const wchar_t *restrict s, wchar_t **restrict p, int base)
{
	return __isoc23_wcstoull(s, p, base);
}

unsigned long long __isoc23_wcstoull_l(const wchar_t *restrict s, wchar_t **restrict p, int base, locale_t loc)
{
	(void)loc;
	return __isoc23_wcstoull(s, p, base);
}

long long __isoc23_wcstoll_l(const wchar_t *restrict s, wchar_t **restrict p, int base, locale_t loc)
{
	(void)loc;
	return __isoc23_wcstoll(s, p, base);
}

unsigned long __isoc23_wcstoul_l(const wchar_t *restrict s, wchar_t **restrict p, int base, locale_t loc)
{
	(void)loc;
	return __isoc23_wcstoul(s, p, base);
}

long __isoc23_wcstol_l(const wchar_t *restrict s, wchar_t **restrict p, int base, locale_t loc)
{
	(void)loc;
	return __isoc23_wcstol(s, p, base);
}

/* Legacy 4-argument __wcsto*_internal ABI shims (thousands-grouping flag unused) */
long int __wcstol_internal(const wchar_t *restrict nptr, wchar_t **restrict endptr, int base, int group)
{
	(void)group;
	return wcstol(nptr, endptr, base);
}

unsigned long int __wcstoul_internal(const wchar_t *restrict nptr, wchar_t **restrict endptr, int base, int group)
{
	(void)group;
	return wcstoul(nptr, endptr, base);
}

long long int __wcstoll_internal(const wchar_t *restrict nptr, wchar_t **restrict endptr, int base, int group)
{
	(void)group;
	return wcstoll(nptr, endptr, base);
}

unsigned long long int __wcstoull_internal(const wchar_t *restrict nptr, wchar_t **restrict endptr, int base, int group)
{
	(void)group;
	return wcstoull(nptr, endptr, base);
}
