#define _GNU_SOURCE
#include <string.h>
#include <stdint.h>
#include <limits.h>

#define ALIGN (sizeof(size_t))
#define ONES ((size_t)-1/UCHAR_MAX)
#define HIGHS (ONES * (UCHAR_MAX/2+1))
#define HASZERO(x) (((x)-ONES) & ~(x) & HIGHS)

void *rawmemchr(const void *src, int c)
{
	const unsigned char *s = src;
	c = (unsigned char)c;
#ifdef __GNUC__
	typedef size_t __attribute__((__may_alias__)) word;
	const word *w;
	for (; (uintptr_t)s % ALIGN; s++)
		if (*s == c) return (void *)s;
	size_t k = ONES * c;
	for (w = (const void *)s; !HASZERO(*w ^ k); w++);
	s = (const void *)w;
#endif
	for (; *s != c; s++);
	return (void *)s;
}

weak_alias(rawmemchr, __rawmemchr);
