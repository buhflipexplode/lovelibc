#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include "dynlink.h"

static size_t mal0_clear(char *p, size_t n)
{
	const size_t pagesz = 4096; /* arbitrary */
	if (n < pagesz) return n;
#ifdef __GNUC__
	typedef uint64_t __attribute__((__may_alias__)) T;
#else
	typedef unsigned char T;
#endif
	char *pp = p + n;
	size_t i = (uintptr_t)pp & (pagesz - 1);
	for (;;) {
		pp = memset(pp - i, 0, i);
		if (pp - p < pagesz) return pp - p;
		for (i = pagesz; i; i -= 2*sizeof(T), pp -= 2*sizeof(T))
		        if (((T *)pp)[-1] | ((T *)pp)[-2])
				break;
	}
}

static int allzerop(void *p)
{
	(void)p;
	return 0;
}
weak_alias(allzerop, __malloc_allzerop);

/*
 * Fallback __libc_calloc_impl used when the active allocator does not supply
 * its own implementation (e.g. mallocng or static lite_malloc without free).
 * Fresh anonymous mappings reported by __malloc_allzerop skip memset entirely,
 * while mal0_clear avoids faulting untouched trailing zero pages.
 */
static void *default_calloc_impl(size_t n)
{
	void *p = __libc_malloc_impl(n);
	if (!p || __malloc_allzerop(p))
		return p;
	n = mal0_clear(p, n);
	return memset(p, 0, n);
}
weak_alias(default_calloc_impl, __libc_calloc_impl);

#ifndef calloc
/*
 * In static binaries, custom user `malloc` overrides weak `malloc` without
 * setting `__malloc_replaced` (which only dynamic linking populates). Passing
 * both addresses through an empty asm barrier prevents C pointer-provenance
 * folding from assuming `malloc != __default_malloc` at compile time.
 */
static inline int is_default_malloc(void)
{
	const void *a = (const void *)malloc;
	const void *b = (const void *)__default_malloc;
	__asm__("" : "+r"(a), "+r"(b));
	return a == b;
}
#endif

void *calloc(size_t m, size_t n)
{
	if (n && m > (size_t)-1/n) {
		errno = ENOMEM;
		return 0;
	}
	n *= m;
#ifdef calloc
	return __libc_calloc_impl(n);
#else
	if (__builtin_expect(!__malloc_replaced && is_default_malloc(), 1))
		return __libc_calloc_impl(n);
	void *p = malloc(n);
	if (!p)
		return 0;
	n = mal0_clear(p, n);
	return memset(p, 0, n);
#endif
}
