#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <poll.h>
#include "libc.h"

int __poll_chk(struct pollfd *fds, nfds_t nfds, int timeout, size_t fdslen)
{
	if (fdslen / sizeof(*fds) < nfds) __chk_fail();
	return poll(fds, nfds, timeout);
}
