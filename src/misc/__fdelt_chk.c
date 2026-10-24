#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <sys/select.h>
#include "libc.h"

long int __fdelt_chk(long int d)
{
	if (d < 0 || d >= FD_SETSIZE) __chk_fail();
	return d / (8 * sizeof(long));
}

long int __fdelt_warn(long int d)
{
	return __fdelt_chk(d);
}
