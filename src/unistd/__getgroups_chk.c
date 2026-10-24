#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <unistd.h>
#include <errno.h>
#include "libc.h"

int __getgroups_chk(int size, gid_t list[], size_t listlen)
{
	if (size < 0) {
		errno = EINVAL;
		return -1;
	}
	if ((size_t)size > listlen / sizeof(gid_t)) __chk_fail();
	return getgroups(size, list);
}
