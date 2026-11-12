#define _BSD_SOURCE
#include <stdlib.h>
#include <malloc.h>
#include <stdint.h>
#include <errno.h>
#include "libc.h"

void *pvalloc(size_t size)
{
	size_t pgsz = PAGE_SIZE;
	if (!pgsz) pgsz = 4096;
	if (size > SIZE_MAX - (pgsz - 1)) {
		errno = ENOMEM;
		return 0;
	}
	size_t rounded = size ? ((size + pgsz - 1) & ~(pgsz - 1)) : pgsz;
	if (rounded > SIZE_MAX - pgsz) {
		errno = ENOMEM;
		return 0;
	}
	return memalign(pgsz, rounded);
}
