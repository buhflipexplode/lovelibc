#define _BSD_SOURCE
#include <wchar.h>

size_t wcslcpy(wchar_t *restrict d, const wchar_t *restrict s, size_t n)
{
	const wchar_t *s0 = s;

	if (n) {
		while (--n && (*d = *s)) d++, s++;
		if (!n) *d = 0;
	}
	while (*s) s++;
	return (size_t)(s - s0);
}
