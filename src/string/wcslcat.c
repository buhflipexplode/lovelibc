#define _BSD_SOURCE
#include <wchar.h>

size_t wcslcat(wchar_t *restrict d, const wchar_t *restrict s, size_t n)
{
	size_t l = n ? wcsnlen(d, n) : 0;
	if (l == n) return l + wcslen(s);
	return l + wcslcpy(d + l, s, n - l);
}
