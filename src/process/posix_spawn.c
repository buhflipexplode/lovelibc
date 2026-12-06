#define _GNU_SOURCE
#include <spawn.h>
#include <sched.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <limits.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include "syscall.h"
#include "lock.h"
#include "pthread_impl.h"
#include "fdop.h"

static int parse_fd_name(const char *s)
{
	int fd = 0;
	if (!*s) return -1;
	for (; *s; s++) {
		unsigned d = (unsigned)*s - '0';
		if (d > 9 || fd > (INT_MAX - (int)d) / 10)
			return -1;
		fd = fd * 10 + (int)d;
	}
	return fd;
}

static int closefrom_rlimit(int from, int p)
{
	struct rlimit rl;
	int maxfd = 1024;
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
			maxfd = 1048576;
		else
			maxfd = (int)rl.rlim_cur;
	}
	for (int fd = from; fd < maxfd; fd++) {
		if (fd != p)
			__syscall(SYS_close, fd);
	}
	return 0;
}

static int closefrom_proc(int from, int p)
{
	int dfd = __syscall(SYS_openat, AT_FDCWD, "/proc/self/fd",
		O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dfd < 0)
		return dfd;

	union {
		char buf[512];
		off_t align;
	} u;
	int closed_any = 0;
	for (;;) {
		int len = __syscall(SYS_getdents, dfd, u.buf, sizeof u.buf);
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
			struct dirent *de = (struct dirent *)(u.buf + pos);
			if (de->d_reclen <= 0 || pos + de->d_reclen > len) {
				__syscall(SYS_close, dfd);
				return -EIO;
			}
			int fd = parse_fd_name(de->d_name);
			if (fd >= from && fd != p && fd != dfd) {
				if (__syscall(SYS_close, fd) != -EBADF)
					closed_any = 1;
			}
			pos += de->d_reclen;
		}
	}
	__syscall(SYS_close, dfd);
	return 0;
}

static int closefrom_child(int from, int p)
{
#ifdef SYS_close_range
	int ret;
	if (p >= from) {
		ret = (from < p)
			? __syscall(SYS_close_range, (unsigned)from, (unsigned)p - 1U, 0)
			: 0;
		if (ret == 0)
			ret = __syscall(SYS_close_range, (unsigned)p + 1U, ~0U, 0);
	} else {
		ret = __syscall(SYS_close_range, (unsigned)from, ~0U, 0);
	}
	if (ret == 0)
		return 0;
	if (ret != -ENOSYS && ret != -EINVAL && ret != -EPERM)
		return ret;
#endif
	if (closefrom_proc(from, p) == 0)
		return 0;
	return closefrom_rlimit(from, p);
}

struct args {
	int p[2];
	sigset_t oldmask;
	const char *path;
	const posix_spawn_file_actions_t *fa;
	const posix_spawnattr_t *restrict attr;
	char *const *argv, *const *envp;
};

static int __sys_dup2(int old, int new)
{
#ifdef SYS_dup2
	return __syscall(SYS_dup2, old, new);
#else
	return __syscall(SYS_dup3, old, new, 0);
#endif
}

static int child(void *args_vp)
{
	int i, ret;
	struct sigaction sa = {0};
	struct args *args = args_vp;
	int p = args->p[1];
	const posix_spawn_file_actions_t *fa = args->fa;
	const posix_spawnattr_t *restrict attr = args->attr;
	sigset_t hset;

	close(args->p[0]);

	/* All signal dispositions must be either SIG_DFL or SIG_IGN
	 * before signals are unblocked. Otherwise a signal handler
	 * from the parent might get run in the child while sharing
	 * memory, with unpredictable and dangerous results. To
	 * reduce overhead, sigaction has tracked for us which signals
	 * potentially have a signal handler. */
	__get_handler_set(&hset);
	for (i=1; i<_NSIG; i++) {
		if ((attr->__flags & POSIX_SPAWN_SETSIGDEF)
		     && sigismember(&attr->__def, i)) {
			sa.sa_handler = SIG_DFL;
		} else if (sigismember(&hset, i)) {
			if (i-32<3U) {
				sa.sa_handler = SIG_IGN;
			} else {
				__libc_sigaction(i, 0, &sa);
				if (sa.sa_handler==SIG_IGN) continue;
				sa.sa_handler = SIG_DFL;
			}
		} else {
			continue;
		}
		__libc_sigaction(i, &sa, 0);
	}

	if ((attr->__flags & (POSIX_SPAWN_SETSCHEDPARAM | POSIX_SPAWN_SETSCHEDULER))
	    == POSIX_SPAWN_SETSCHEDPARAM) {
		struct sched_param sp = { .sched_priority = attr->__prio };
		if ((ret = __syscall(SYS_sched_setparam, 0, &sp)) < 0)
			goto fail;
	} else if (attr->__flags & POSIX_SPAWN_SETSCHEDULER) {
		struct sched_param sp = { .sched_priority = attr->__prio };
		if ((ret = __syscall(SYS_sched_setscheduler, 0, attr->__pol, &sp)) < 0)
			goto fail;
	}

	if (attr->__flags & POSIX_SPAWN_SETSID)
		if ((ret=__syscall(SYS_setsid)) < 0)
			goto fail;

	if (attr->__flags & POSIX_SPAWN_SETPGROUP)
		if ((ret=__syscall(SYS_setpgid, 0, attr->__pgrp)))
			goto fail;

	/* Use syscalls directly because the library functions attempt
	 * to do a multi-threaded synchronized id-change, which would
	 * trash the parent's state. */
	if (attr->__flags & POSIX_SPAWN_RESETIDS)
		if ((ret=__syscall(SYS_setgid, __syscall(SYS_getgid))) ||
		    (ret=__syscall(SYS_setuid, __syscall(SYS_getuid))) )
			goto fail;

	if (fa && fa->__actions) {
		struct fdop *op;
		int fd;
		for (op = fa->__actions; op->next; op = op->next);
		for (; op; op = op->prev) {
			/* It's possible that a file operation would clobber
			 * the pipe fd used for synchronizing with the
			 * parent. To avoid that, we dup the pipe onto
			 * an unoccupied fd. */
			if (op->cmd != FDOP_CLOSEFROM && op->fd == p) {
				ret = __syscall(SYS_dup, p);
				if (ret < 0) goto fail;
				__syscall(SYS_close, p);
				p = ret;
			}
			switch(op->cmd) {
			case FDOP_CLOSE:
				__syscall(SYS_close, op->fd);
				break;
			case FDOP_DUP2:
				fd = op->srcfd;
				if (fd == p) {
					ret = -EBADF;
					goto fail;
				}
				if (fd != op->fd) {
					if ((ret=__sys_dup2(fd, op->fd))<0)
						goto fail;
				} else {
					ret = __syscall(SYS_fcntl, fd, F_GETFD);
					ret = __syscall(SYS_fcntl, fd, F_SETFD,
					                ret & ~FD_CLOEXEC);
					if (ret<0)
						goto fail;
				}
				break;
			case FDOP_OPEN:
				fd = __sys_open(op->path, op->oflag, op->mode);
				if ((ret=fd) < 0) goto fail;
				if (fd != op->fd) {
					if ((ret=__sys_dup2(fd, op->fd))<0)
						goto fail;
					__syscall(SYS_close, fd);
				}
				break;
			case FDOP_CHDIR:
				ret = __syscall(SYS_chdir, op->path);
				if (ret<0) goto fail;
				break;
			case FDOP_FCHDIR:
				ret = __syscall(SYS_fchdir, op->fd);
				if (ret<0) goto fail;
				break;
			case FDOP_CLOSEFROM:
				ret = closefrom_child(op->fd, p);
				if (ret<0) goto fail;
				break;
			}
		}
	}

	/* Close-on-exec flag may have been lost if we moved the pipe
	 * to a different fd. We don't use F_DUPFD_CLOEXEC above because
	 * it would fail on older kernels and atomicity is not needed --
	 * in this process there are no threads or signal handlers. */
	__syscall(SYS_fcntl, p, F_SETFD, FD_CLOEXEC);

	pthread_sigmask(SIG_SETMASK, (attr->__flags & POSIX_SPAWN_SETSIGMASK)
		? &attr->__mask : &args->oldmask, 0);

	int (*exec)(const char *, char *const *, char *const *) =
		attr->__fn ? (int (*)())attr->__fn : execve;

	exec(args->path, args->argv, args->envp);
	ret = -errno;

fail:
	/* Since sizeof errno < PIPE_BUF, the write is atomic. */
	ret = -ret;
	if (ret) {
		int r;
		do r = __syscall(SYS_write, p, &ret, sizeof ret);
		while (r<0 && r!=-EPIPE);
	}
	_exit(127);
}


hidden int __posix_spawnx(pid_t *restrict res, int *restrict pidfd,
	const char *restrict path, const posix_spawn_file_actions_t *restrict fa,
	const posix_spawnattr_t *restrict attr,
	char *const argv[restrict], char *const envp[restrict])
{
	pid_t pid;
	int pfd = -1;
	char stack[1024+PATH_MAX];
	int ec=0, cs;
	struct args args;
	int clone_flags = CLONE_VM|CLONE_VFORK|SIGCHLD;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);

	args.path = path;
	args.fa = fa;
	args.attr = attr ? attr : &(const posix_spawnattr_t){0};
	args.argv = argv;
	args.envp = envp;
	pthread_sigmask(SIG_BLOCK, SIGALL_SET, &args.oldmask);

	/* The lock guards both against seeing a SIGABRT disposition change
	 * by abort and against leaking the pipe fd to fork-without-exec. */
	LOCK(__abort_lock);

	if (pipe2(args.p, O_CLOEXEC)) {
		UNLOCK(__abort_lock);
		ec = errno;
		goto fail;
	}

	if (pidfd)
		clone_flags |= CLONE_PIDFD;

	pid = __clone(child, stack+sizeof stack, clone_flags,
		&args, pidfd ? &pfd : 0, 0, 0);
	close(args.p[1]);
	UNLOCK(__abort_lock);

	if (pid > 0) {
		if (read(args.p[0], &ec, sizeof ec) != sizeof ec) ec = 0;
		else waitpid(pid, &(int){0}, 0);
	} else {
		ec = -pid;
	}

	close(args.p[0]);

	if (ec) {
		if (pfd >= 0) __syscall(SYS_close, pfd);
	} else {
		if (res) *res = pid;
		if (pidfd) *pidfd = pfd;
	}

fail:
	pthread_sigmask(SIG_SETMASK, &args.oldmask, 0);
	pthread_setcancelstate(cs, 0);

	return ec;
}

int posix_spawn(pid_t *restrict res, const char *restrict path,
	const posix_spawn_file_actions_t *fa,
	const posix_spawnattr_t *restrict attr,
	char *const argv[restrict], char *const envp[restrict])
{
	return __posix_spawnx(res, 0, path, fa, attr, argv, envp);
}
