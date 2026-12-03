#define _ISOC23_SOURCE
#include <stdlib.h>
#include <stdint.h>

size_t memalignment(const void *p)
{
	uintptr_t v;
	if (!p)
		return 0;
	v = (uintptr_t)p;
	return (size_t)(v & -v);
}
