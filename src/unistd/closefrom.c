#define _GNU_SOURCE
#include <unistd.h>
#include <errno.h>
#include "closefrom_impl.h"

void closefrom(int lowfd)
{
	int saved_errno = errno;
	unsigned int from = lowfd < 0 ? 0U : (unsigned int)lowfd;

	__closefrom_impl(from, -1, 0);
	errno = saved_errno;
}
