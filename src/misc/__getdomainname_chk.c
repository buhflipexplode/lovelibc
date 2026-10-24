#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <unistd.h>
#include "libc.h"

int __getdomainname_chk(char *buf, size_t buflen, size_t nreal)
{
	if (buflen > nreal) __chk_fail();
	return getdomainname(buf, buflen);
}
