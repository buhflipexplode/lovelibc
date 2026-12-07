#include <stdlib.h>
#include "dynlink.h"

extern hidden void __default_free(void *);

/*
 * Detect static-archive interposition of `free` (where `__malloc_replaced` is
 * still 0) across an opaque asm barrier so C pointer-provenance folding cannot
 * elide the `free == __default_free` check.
 */
static inline int is_default_free(void)
{
	const void *a = (const void *)free;
	const void *b = (const void *)__default_free;
	__asm__("" : "+r"(a), "+r"(b));
	return a == b;
}

void free_sized(void *ptr, size_t size)
{
	(void)size;
	if (__builtin_expect(!__malloc_replaced && is_default_free(), 1)) {
		__libc_free(ptr);
		return;
	}
	free(ptr);
}

void free_aligned_sized(void *ptr, size_t alignment, size_t size)
{
	(void)alignment;
	(void)size;
	if (__builtin_expect(!__malloc_replaced && is_default_free(), 1)) {
		__libc_free(ptr);
		return;
	}
	free(ptr);
}
