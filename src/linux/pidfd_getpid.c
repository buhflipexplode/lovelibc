#include <sys/pidfd.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>
#include "syscall.h"

static int parse_pid_line(const char *line, size_t len, pid_t *out)
{
	size_t i = 4;
	int neg = 0;
	unsigned long long val = 0;
	unsigned long long limit = INT_MAX;
	int any = 0;

	if (len < 4 || memcmp(line, "Pid:", 4) != 0)
		return 0;

	while (i < len && (line[i] == ' ' || line[i] == '\t'))
		i++;

	if (i < len && line[i] == '-') {
		neg = 1;
		limit = (unsigned long long)INT_MAX + 1ULL;
		i++;
	}

	while (i < len && line[i] >= '0' && line[i] <= '9') {
		unsigned d = (unsigned)(line[i] - '0');
		if (val > (limit - d) / 10)
			return -1;
		val = val * 10 + d;
		any = 1;
		i++;
	}

	if (!any)
		return -1;

	while (i < len && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r'))
		i++;

	if (i != len)
		return -1;

	if (neg) {
		if (val == (unsigned long long)INT_MAX + 1ULL)
			*out = (pid_t)INT_MIN;
		else
			*out = (pid_t)(-(long long)val);
	} else {
		*out = (pid_t)val;
	}
	return 1;
}

/* Translate /proc/self/fdinfo/<fd> Pid: values to pidfd_getpid(2) semantics:
 * Pid: 0 means the target process is outside the caller's PID namespace
 * (EREMOTE), and Pid: -1 means the target process has already been reaped
 * (ESRCH). Missing Pid: lines indicate fd is not a pidfd (EBADF). */
static pid_t finish_pid_result(long infofd, int pr, pid_t pid)
{
	__syscall(SYS_close, infofd);
	if (pr < 0) {
		errno = EBADF;
		return -1;
	}
	if (pid == 0) {
		errno = EREMOTE;
		return -1;
	}
	if (pid < 0) {
		errno = ESRCH;
		return -1;
	}
	return pid;
}

static pid_t fdinfo_getpid(int fd)
{
	static const char prefix[] = "/proc/self/fdinfo/";
	char path[64];
	char tmp[16];
	unsigned int u = (unsigned int)fd;
	size_t n = 0, i = 0;

	memcpy(path, prefix, sizeof(prefix) - 1);
	do {
		tmp[n++] = (char)('0' + (u % 10));
		u /= 10;
	} while (u);
	while (n--)
		path[sizeof(prefix) - 1 + i++] = tmp[n];
	path[sizeof(prefix) - 1 + i] = '\0';

	long infofd = __syscall(SYS_openat, AT_FDCWD, path, O_RDONLY | O_CLOEXEC, 0);
	if (infofd < 0) {
		if (infofd == -ENOENT && __syscall(SYS_fcntl, fd, F_GETFD) < 0)
			errno = EBADF;
		else
			errno = -infofd;
		return -1;
	}

	char buf[512];
	size_t len = 0;
	int skip_line = 0;
	int err = EBADF;

	for (;;) {
		long r = __syscall(SYS_read, infofd, buf + len, sizeof(buf) - len);
		if (r < 0) {
			if (r == -EINTR)
				continue;
			err = -r;
			break;
		}
		if (r == 0) {
			if (len > 0 && !skip_line) {
				pid_t pid = 0;
				int pr = parse_pid_line(buf, len, &pid);
				if (pr != 0)
					return finish_pid_result(infofd, pr, pid);
			}
			err = EBADF;
			break;
		}

		len += (size_t)r;
		size_t start = 0;
		for (size_t pos = 0; pos < len; pos++) {
			if (buf[pos] != '\n')
				continue;
			if (skip_line) {
				skip_line = 0;
			} else {
				pid_t pid = 0;
				int pr = parse_pid_line(buf + start, pos - start, &pid);
				if (pr != 0)
					return finish_pid_result(infofd, pr, pid);
			}
			start = pos + 1;
		}

		if (start > 0) {
			memmove(buf, buf + start, len - start);
			len -= start;
		} else if (len == sizeof(buf)) {
			skip_line = 1;
			len = 0;
		}
	}

	__syscall(SYS_close, infofd);
	errno = err;
	return -1;
}

pid_t pidfd_getpid(int fd)
{
	if (fd < 0) {
		errno = EBADF;
		return -1;
	}

	/* Prefer PIDFD_GET_INFO ioctl (Linux >= 6.13); fall back to parsing
	 * /proc/self/fdinfo/<fd> on older kernels where ioctl returns ENOTTY/EINVAL. */
	struct pidfd_info info = { .mask = PIDFD_INFO_PID };
	long r = __syscall(SYS_ioctl, fd, PIDFD_GET_INFO, &info);
	if (r == 0)
		return (pid_t)info.pid;

	if (r != -ENOTTY && r != -EINVAL) {
		errno = -r;
		return -1;
	}

	return fdinfo_getpid(fd);
}
