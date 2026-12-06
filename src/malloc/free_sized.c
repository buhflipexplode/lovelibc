#include <stdlib.h>
#include "dynlink.h"

void free_sized(void *ptr, size_t size)
{
	(void)size;
	if (__builtin_expect(!__malloc_replaced && free == __default_free, 1)) {
		__libc_free(ptr);
		return;
	}
	free(ptr);
}

void free_aligned_sized(void *ptr, size_t alignment, size_t size)
{
	(void)alignment;
	(void)size;
	if (__builtin_expect(!__malloc_replaced && free == __default_free, 1)) {
		__libc_free(ptr);
		return;
	}
	free(ptr);
}
