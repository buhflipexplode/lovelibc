#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <unistd.h>
#include "libc.h"

char *__getcwd_chk(char *buf, size_t size, size_t buflen)
{
	if (size > buflen) __chk_fail();
	return getcwd(buf, size);
}
