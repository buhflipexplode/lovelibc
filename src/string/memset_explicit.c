#define _ISOC23_SOURCE
#undef _FORTIFY_SOURCE
#include <string.h>

/*
 * Compiler memory barrier with `s` live in an input operand prevents dead-store
 * elimination when wiping sensitive stack/heap buffers right before lifetime end.
 */
void *memset_explicit(void *s, int c, size_t n)
{
	s = memset(s, c, n);
	__asm__ __volatile__ ("" : : "r"(s) : "memory");
	return s;
}
