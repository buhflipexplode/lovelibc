#define _GNU_SOURCE
#include <stdlib.h>

void free_sized(void *ptr, size_t size)
{
	(void)size;
	free(ptr);
}

void free_aligned_sized(void *ptr, size_t alignment, size_t size)
{
	(void)alignment;
	(void)size;
	free(ptr);
}
