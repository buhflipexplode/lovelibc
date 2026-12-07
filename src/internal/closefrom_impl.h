#ifndef _CLOSEFROM_IMPL_H
#define _CLOSEFROM_IMPL_H

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <sys/resource.h>
#include "syscall.h"

#define CLOSEFROM_FAIL_ON_ERR 1U

/* Kernel linux_dirent64 layout returned by SYS_getdents64. */
struct closefrom_dirent64 {
	uint64_t d_ino;
	int64_t d_off;
	unsigned short d_reclen;
	unsigned char d_type;
	char d_name[];
};

static inline int __closefrom_parse_fd(const char *s, unsigned int *out)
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

/* Bound fallback linear scans by RLIMIT_NOFILE, capped at 1M descriptors
 * so RLIM_INFINITY cannot stall process teardown or spawn. */
static inline unsigned int __closefrom_nofile_cap(void)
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

/* Enumerate /proc/self/fd via SYS_getdents64 to close only open descriptors
 * >= from (preserving keep_fd when >= 0). If the descriptor table is full,
 * close one candidate descriptor first to free a slot for openat(). */
static inline int __closefrom_proc(unsigned int from, int keep_fd)
{
	int dfd = __syscall(SYS_openat, AT_FDCWD, "/proc/self/fd",
		O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dfd == -EMFILE || dfd == -ENFILE || dfd == -ENOMEM) {
		unsigned int cap = __closefrom_nofile_cap();
		for (unsigned int fd = from; fd < cap; fd++) {
			if (keep_fd >= 0 && fd == (unsigned int)keep_fd)
				continue;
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
			/* Rewind and rescan until a pass closes nothing, in case
			 * closing descriptors shifted procfs directory offsets. */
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
			struct closefrom_dirent64 *de = (struct closefrom_dirent64 *)(u.buf + pos);
			unsigned int fd;
			if (de->d_reclen == 0 || pos + de->d_reclen > len) {
				__syscall(SYS_close, dfd);
				return -EIO;
			}
			if (__closefrom_parse_fd(de->d_name, &fd) == 0
			    && fd >= from
			    && fd != (unsigned int)dfd
			    && (keep_fd < 0 || fd != (unsigned int)keep_fd)) {
				if (__syscall(SYS_close, (int)fd) != -EBADF)
					closed_any = 1;
			}
			pos += de->d_reclen;
		}
	}

	__syscall(SYS_close, dfd);
	return 0;
}

/* Close all file descriptors >= from except keep_fd (pass -1 to close all).
 * Prefers close_range(2) (Linux >= 5.9), falls back to /proc/self/fd, and
 * finally sweeps [from, RLIMIT_NOFILE) when procfs is unavailable. When
 * CLOSEFROM_FAIL_ON_ERR is set in flags, hard close_range errors other than
 * ENOSYS/EINVAL/EPERM are returned directly to the caller. */
static inline int __closefrom_impl(unsigned int from, int keep_fd, unsigned int flags)
{
#ifdef SYS_close_range
	int ret;
	if (keep_fd >= 0 && (unsigned int)keep_fd >= from) {
		unsigned int kfd = (unsigned int)keep_fd;
		ret = (from < kfd) ? __syscall(SYS_close_range, from, kfd - 1U, 0) : 0;
		if (ret == 0 && kfd != ~0U)
			ret = __syscall(SYS_close_range, kfd + 1U, ~0U, 0);
	} else {
		ret = __syscall(SYS_close_range, from, ~0U, 0);
	}
	if (ret == 0)
		return 0;
	if ((flags & CLOSEFROM_FAIL_ON_ERR) && ret != -ENOSYS && ret != -EINVAL && ret != -EPERM)
		return ret;
#else
	(void)flags;
#endif
	if (__closefrom_proc(from, keep_fd) == 0)
		return 0;

	unsigned int cap = __closefrom_nofile_cap();
	for (unsigned int fd = from; fd < cap; fd++) {
		if (keep_fd < 0 || fd != (unsigned int)keep_fd)
			__syscall(SYS_close, (int)fd);
	}
	return 0;
}

#endif
