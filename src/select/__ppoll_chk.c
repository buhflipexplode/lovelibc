#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <poll.h>
#include "libc.h"

int __ppoll_chk(struct pollfd *fds, nfds_t nfds, const struct timespec *timeout, const sigset_t *ss, size_t fdslen)
{
	if (fdslen / sizeof(*fds) < nfds) __chk_fail();
	return ppoll(fds, nfds, timeout, ss);
}

#if _REDIR_TIME64
weak_alias(__ppoll_chk, __ppoll64_chk);
#endif
