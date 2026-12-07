#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>
#include <stdint.h>
#include <limits.h>

/*
 * Word-at-a-time (SWAR) byte search without an explicit length bound:
 * - Align `s` to sizeof(size_t) byte-by-byte first so subsequent word loads
 *   never straddle a page boundary before inspecting earlier bytes in the page.
 * - Broadcast target byte `c` across all lanes via `k = ONES * c`; XORing a
 *   loaded word with `k` turns any matching lane into 0x00, which HASZERO()
 *   detects in parallel via (((x - 0x01..01) & ~x) & 0x80..80).
 */
#define ALIGN      (sizeof(size_t))
#define ONES       ((size_t)-1 / UCHAR_MAX)
#define HIGHS      (ONES * (UCHAR_MAX / 2 + 1))
#define HASZERO(x) (((x) - ONES) & ~(x) & HIGHS)

void *rawmemchr(const void *src, int c)
{
	const unsigned char *s = src;
	c = (unsigned char)c;
#ifdef __GNUC__
	typedef size_t __attribute__((__may_alias__)) word;
	const word *w;
	for (; (uintptr_t)s % ALIGN; s++)
		if (*s == c) return (void *)s;
	size_t k = ONES * (size_t)c;
	for (w = (const void *)s; !HASZERO(*w ^ k); w++);
	s = (const void *)w;
#endif
	for (; *s != c; s++);
	return (void *)s;
}

weak_alias(rawmemchr, __rawmemchr);
