#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <unistd.h>
#include "libc.h"

int __getlogin_r_chk(char *buf, size_t size, size_t buflen)
{
	if (size > buflen) __chk_fail();
	return getlogin_r(buf, size);
}
