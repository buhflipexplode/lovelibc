#include <stdlib.h>
#include <malloc.h>

void cfree(void *ptr)
{
	free(ptr);
}
