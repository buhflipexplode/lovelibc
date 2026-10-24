#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <unistd.h>
#include <errno.h>
#include "libc.h"

char *__getwd_chk(char *buf, size_t buflen)
{
	char *ret = getcwd(buf, buflen);
	if (!ret && errno == ERANGE) __chk_fail();
	return ret;
}
