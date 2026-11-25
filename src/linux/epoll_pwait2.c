#include <sys/epoll.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include "syscall.h"

int epoll_pwait2(int fd, struct epoll_event *ev, int cnt, const struct timespec *to, const sigset_t *sigs)
{
#ifdef SYS_epoll_pwait2
	long long ts64[2];
	const void *kto = to;
	if (to && sizeof(to->tv_sec) == 4) {
		ts64[0] = to->tv_sec;
		ts64[1] = to->tv_nsec;
		kto = ts64;
	}
	return syscall_cp(SYS_epoll_pwait2, fd, ev, cnt, kto, sigs, _NSIG/8);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
