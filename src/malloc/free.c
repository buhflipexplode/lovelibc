#include <stdlib.h>

hidden void __default_free(void *p)
{
	__libc_free(p);
}

weak_alias(__default_free, free);
