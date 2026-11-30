#define _GNU_SOURCE
#include <features.h>
#undef __REDIR
#define __REDIR(x,y)
#include <dlfcn.h>
#include "dynlink.h"

void *dlvsym(void *restrict p, const char *restrict s, const char *restrict v)
{
	return __dlvsym(p, s, v, __builtin_return_address(0));
}

#if _REDIR_TIME64
void *__dlvsym_time64(void *restrict p, const char *restrict s, const char *restrict v)
{
	return __dlvsym_redir_time64(p, s, v, __builtin_return_address(0));
}
#endif
