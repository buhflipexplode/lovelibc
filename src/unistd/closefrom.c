#define _GNU_SOURCE
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdint.h>
#include <limits.h>
#include <sys/resource.h>
#include "syscall.h"

struct k_dirent64 {
	uint64_t d_ino;
	int64_t d_off;
	unsigned short d_reclen;
	unsigned char d_type;
	char d_name[];
};

static int parse_fd_name(const char *s, unsigned int *out)
{
	unsigned int val = 0;
	if (!*s) return -1;
	for (; *s; s++) {
		unsigned int d = (unsigned int)(unsigned char)*s - '0';
		if (d > 9 || val > (UINT_MAX - d) / 10U)
			return -1;
		val = val * 10U + d;
	}
	*out = val;
	return 0;
}

static unsigned int get_nofile_cap(void)
{
	struct rlimit rl;
	unsigned long long maxfd = 1024ULL;
	int ret = __syscall(SYS_prlimit64, 0, RLIMIT_NOFILE, 0, &rl);
#ifdef SYS_getrlimit
	if (ret == -ENOSYS) {
		unsigned long k_rlim[2];
		ret = __syscall(SYS_getrlimit, RLIMIT_NOFILE, k_rlim);
		if (ret == 0)
			rl.rlim_cur = k_rlim[0] == -1UL ? RLIM_INFINITY : k_rlim[0];
	}
#endif
	if (ret == 0) {
		if (rl.rlim_cur >= SYSCALL_RLIM_INFINITY || rl.rlim_cur > 1048576ULL)
			maxfd = 1048576ULL;
		else
			maxfd = (unsigned long long)rl.rlim_cur;
	}
	return (unsigned int)maxfd;
}

static int closefrom_proc(unsigned int from)
{
	int dfd = __syscall(SYS_openat, AT_FDCWD, "/proc/self/fd",
		O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dfd == -EMFILE || dfd == -ENFILE || dfd == -ENOMEM) {
		unsigned int cap = get_nofile_cap();
		for (unsigned int fd = from; fd < cap; fd++) {
			if (__syscall(SYS_close, (int)fd) != -EBADF)
				break;
		}
		dfd = __syscall(SYS_openat, AT_FDCWD, "/proc/self/fd",
			O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	}
	if (dfd < 0)
		return dfd;

	union {
		char buf[512];
		uint64_t align;
	} u;
	int closed_any = 0;

	for (;;) {
		int len = __syscall(SYS_getdents64, dfd, u.buf, sizeof u.buf);
		if (len < 0) {
			__syscall(SYS_close, dfd);
			return len;
		}
		if (len == 0) {
			if (!closed_any)
				break;
			closed_any = 0;
#ifdef SYS__llseek
			off_t dummy;
			int r = __syscall(SYS__llseek, dfd, 0, 0, &dummy, SEEK_SET);
#else
			int r = __syscall(SYS_lseek, dfd, 0, SEEK_SET);
#endif
			if (r < 0) {
				__syscall(SYS_close, dfd);
				return r;
			}
			continue;
		}
		for (int pos = 0; pos < len;) {
			struct k_dirent64 *de = (struct k_dirent64 *)(u.buf + pos);
			unsigned int fd;
			if (de->d_reclen == 0 || pos + de->d_reclen > len) {
				__syscall(SYS_close, dfd);
				return -EIO;
			}
			if (parse_fd_name(de->d_name, &fd) == 0 && fd >= from && fd != (unsigned int)dfd) {
				if (__syscall(SYS_close, (int)fd) != -EBADF)
					closed_any = 1;
			}
			pos += de->d_reclen;
		}
	}

	__syscall(SYS_close, dfd);
	return 0;
}

void closefrom(int lowfd)
{
	int saved_errno = errno;
	unsigned int from = lowfd < 0 ? 0U : (unsigned int)lowfd;

#ifdef SYS_close_range
	if (__syscall(SYS_close_range, from, ~0U, 0) == 0) {
		errno = saved_errno;
		return;
	}
#endif
	if (closefrom_proc(from) != 0) {
		unsigned int cap = get_nofile_cap();
		for (unsigned int fd = from; fd < cap; fd++)
			__syscall(SYS_close, (int)fd);
	}
	errno = saved_errno;
}
