#include <errno.h>
#include <sys/futex.h>
#include "syscall.h"

int futex_waitv(struct futex_waitv *waiters, unsigned int nr_futexes,
	unsigned int flags, struct timespec *timeout, clockid_t clockid)
{
#ifdef SYS_futex_waitv
	if (sizeof(struct timespec) == 16 && sizeof(time_t) == 8 && sizeof(long) == 8) {
		return syscall(SYS_futex_waitv, waiters, nr_futexes, flags,
			timeout, clockid);
	} else if (timeout) {
		long long ts[2];
		ts[0] = timeout->tv_sec;
		ts[1] = timeout->tv_nsec;
		return syscall(SYS_futex_waitv, waiters, nr_futexes, flags,
			ts, clockid);
	} else {
		return syscall(SYS_futex_waitv, waiters, nr_futexes, flags,
			0, clockid);
	}
#else
	return __syscall_ret(-ENOSYS);
#endif
}
