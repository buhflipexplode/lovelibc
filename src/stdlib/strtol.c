#include "stdio_impl.h"
#include "intscan.h"
#include "shgetc.h"
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <ctype.h>
#include <locale.h>

/*
 * Integer string conversion core.
 *
 * Notes:
 *   - c23 != 0 selects __intscan_c23, which recognizes C23 0b/0B binary
 *     prefixes in base 0 and base 2 (__isoc23_strto* ABI family).
 *   - __intscan sets errno = EINVAL both for invalid base and for empty/
 *     unconvertible subject sequences; ISO C requires errno to remain
 *     unchanged when base is valid (0 or 2..36) and no digits were matched.
 */
static unsigned long long strtox(const char *s, char **p, int base,
	unsigned long long lim, int c23)
{
	int saved_errno = errno;
	FILE f;

	sh_fromstring(&f, s);
	shlim(&f, 0);
	unsigned long long y = c23
		? __intscan_c23(&f, base, 1, lim)
		: __intscan(&f, base, 1, lim);
	size_t cnt = shcnt(&f);
	if ((base == 0 || (base >= 2 && base <= 36)) && cnt == 0 && errno == EINVAL)
		errno = saved_errno;
	if (p)
		*p = (char *)s + cnt;
	return y;
}

unsigned long long strtoull(const char *restrict s, char **restrict p, int base)
{
	return strtox(s, p, base, ULLONG_MAX, 0);
}

long long strtoll(const char *restrict s, char **restrict p, int base)
{
	return strtox(s, p, base, LLONG_MIN, 0);
}

unsigned long strtoul(const char *restrict s, char **restrict p, int base)
{
	return strtox(s, p, base, ULONG_MAX, 0);
}

long strtol(const char *restrict s, char **restrict p, int base)
{
	return strtox(s, p, base, 0UL + LONG_MIN, 0);
}

intmax_t strtoimax(const char *restrict s, char **restrict p, int base)
{
	return strtoll(s, p, base);
}

uintmax_t strtoumax(const char *restrict s, char **restrict p, int base)
{
	return strtoull(s, p, base);
}

unsigned long long __isoc23_strtoull(const char *restrict s, char **restrict p, int base)
{
	return strtox(s, p, base, ULLONG_MAX, 1);
}

long long __isoc23_strtoll(const char *restrict s, char **restrict p, int base)
{
	return strtox(s, p, base, LLONG_MIN, 1);
}

unsigned long __isoc23_strtoul(const char *restrict s, char **restrict p, int base)
{
	return strtox(s, p, base, ULONG_MAX, 1);
}

long __isoc23_strtol(const char *restrict s, char **restrict p, int base)
{
	return strtox(s, p, base, 0UL + LONG_MIN, 1);
}

intmax_t __isoc23_strtoimax(const char *restrict s, char **restrict p, int base)
{
	return __isoc23_strtoll(s, p, base);
}

uintmax_t __isoc23_strtoumax(const char *restrict s, char **restrict p, int base)
{
	return __isoc23_strtoull(s, p, base);
}

unsigned long long __isoc23_strtoull_l(const char *restrict s, char **restrict p, int base, locale_t loc)
{
	(void)loc;
	return __isoc23_strtoull(s, p, base);
}

long long __isoc23_strtoll_l(const char *restrict s, char **restrict p, int base, locale_t loc)
{
	(void)loc;
	return __isoc23_strtoll(s, p, base);
}

unsigned long __isoc23_strtoul_l(const char *restrict s, char **restrict p, int base, locale_t loc)
{
	(void)loc;
	return __isoc23_strtoul(s, p, base);
}

long __isoc23_strtol_l(const char *restrict s, char **restrict p, int base, locale_t loc)
{
	(void)loc;
	return __isoc23_strtol(s, p, base);
}

#undef strtoull_l
#undef strtoll_l
#undef strtoul_l
#undef strtol_l

unsigned long long strtoull_l(const char *restrict s, char **restrict p, int base, locale_t loc)
{
	(void)loc;
	return strtoull(s, p, base);
}

long long strtoll_l(const char *restrict s, char **restrict p, int base, locale_t loc)
{
	(void)loc;
	return strtoll(s, p, base);
}

unsigned long strtoul_l(const char *restrict s, char **restrict p, int base, locale_t loc)
{
	(void)loc;
	return strtoul(s, p, base);
}

long strtol_l(const char *restrict s, char **restrict p, int base, locale_t loc)
{
	(void)loc;
	return strtol(s, p, base);
}

weak_alias(strtol, __strtol_internal);
weak_alias(strtoul, __strtoul_internal);
weak_alias(strtoll, __strtoll_internal);
weak_alias(strtoull, __strtoull_internal);
weak_alias(strtoimax, __strtoimax_internal);
weak_alias(strtoumax, __strtoumax_internal);
weak_alias(strtoll, __strtoq_internal);
weak_alias(strtoull, __strtouq_internal);
weak_alias(strtoll, strtoq);
weak_alias(strtoull, strtouq);
