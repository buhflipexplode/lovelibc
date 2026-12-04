#define _GNU_SOURCE
#include <unistd.h>
#include <sys/uio.h>
#include <fcntl.h>
#include <errno.h>
#include "syscall.h"

ssize_t pwrite(int fd, const void *buf, size_t size, off_t ofs)
{
	int fl = __syscall(SYS_fcntl, fd, F_GETFL);
	if (fl >= 0 && (fl & O_APPEND)) {
		if (ofs == -1) ofs--;
		long r = __syscall_cp(SYS_pwritev2, fd,
			(&(struct iovec){ .iov_base = (void *)buf, .iov_len = size }),
			1, (long)(ofs), (long)(ofs>>32), RWF_NOAPPEND);
		if (r == -ENOSYS) r = -EOPNOTSUPP;
		return __syscall_ret(r);
	}
	return syscall_cp(SYS_pwrite, fd, buf, size, __SYSCALL_LL_PRW(ofs));
}

#undef pwrite64
weak_alias(pwrite, pwrite64);
weak_alias(pwrite, __pwrite64);
