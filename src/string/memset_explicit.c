#define _ISOC23_SOURCE
#include <string.h>

void *memset_explicit(void *s, int c, size_t n)
{
	s = memset(s, c, n);
	__asm__ __volatile__ ("" : : "r"(s) : "memory");
	return s;
}
