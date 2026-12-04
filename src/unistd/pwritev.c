#define _GNU_SOURCE
#include <sys/uio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include "syscall.h"

ssize_t pwritev(int fd, const struct iovec *iov, int count, off_t ofs)
{
	int fl = __syscall(SYS_fcntl, fd, F_GETFL);
	if (fl >= 0 && (fl & O_APPEND)) {
		if (ofs == -1) ofs--;
		long r = __syscall_cp(SYS_pwritev2, fd, iov, count,
			(long)(ofs), (long)(ofs>>32), RWF_NOAPPEND);
		if (r == -ENOSYS) r = -EOPNOTSUPP;
		return __syscall_ret(r);
	}
	return syscall_cp(SYS_pwritev, fd, iov, count,
		(long)(ofs), (long)(ofs>>32));
}

#undef pwritev64
weak_alias(pwritev, pwritev64);
