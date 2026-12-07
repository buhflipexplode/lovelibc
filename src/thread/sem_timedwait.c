#define _GNU_SOURCE
#include <semaphore.h>
#include <limits.h>
#include <time.h>
#include <errno.h>
#include "futex.h"
#include "syscall.h"
#include "pthread_impl.h"

#define IS32BIT(x) !((x)+0x80000000ULL>>32)
#define CLAMP(x) (int)(IS32BIT(x) ? (x) : 0x7fffffffU+((0ULL+(x))>>63))

static void cleanup(void *p)
{
	a_dec(p);
}

static int sem_futex4_cp(volatile void *addr, int op, int val, const struct timespec *to)
{
	int r;
#ifdef SYS_futex_time64
	time_t s = to->tv_sec;
	long ns = to->tv_nsec;
	r = -ENOSYS;
	if (SYS_futex == SYS_futex_time64 || !IS32BIT(s))
		r = __syscall_cp(SYS_futex_time64, addr, op, val,
			((long long[]){s, ns}));
	if (SYS_futex == SYS_futex_time64 || r != -ENOSYS) return r;
	to = (void *)(long[]){CLAMP(s), ns};
#endif
	r = __syscall_cp(SYS_futex, addr, op, val, to);
	if (r != -ENOSYS) return r;
	return __syscall_cp(SYS_futex, addr, op & ~FUTEX_PRIVATE, val, to);
}

/* Unlike __timedwait_cp, sem_clockwait guards signed time_t subtraction
 * against INT64_MIN deadlines and preserves raw EINTR without consulting
 * __eintr_valid_flag. */
static int sem_futex_wait_cp(volatile int *addr, int val,
	clockid_t clk, const struct timespec *at, int priv)
{
	int r;
	struct timespec to;

	if (priv) priv = FUTEX_PRIVATE;

	if ((unsigned long)at->tv_nsec >= 1000000000UL) return EINVAL;
	if (__clock_gettime(clk, &to)) return EINVAL;
	if (at->tv_sec < to.tv_sec) return ETIMEDOUT;
	to.tv_sec = at->tv_sec - to.tv_sec;
	if ((to.tv_nsec = at->tv_nsec - to.tv_nsec) < 0) {
		if (to.tv_sec == 0) return ETIMEDOUT;
		to.tv_sec--;
		to.tv_nsec += 1000000000;
	}

	r = -sem_futex4_cp(addr, FUTEX_WAIT|priv, val, &to);
	if (r != EINTR && r != ETIMEDOUT && r != ECANCELED && r != EOVERFLOW) r = 0;
	return r;
}

static int do_sem_wait(sem_t *restrict sem, clockid_t clk,
	const struct timespec *restrict at, int raw_clockwait)
{
	int saved_errno = errno;

	pthread_testcancel();

	if (!sem_trywait(sem)) {
		errno = saved_errno;
		return 0;
	}

	int spins = 100;
	while (spins-- && !(sem->__val[0] & SEM_VALUE_MAX) && !sem->__val[1])
		a_spin();

	while (sem_trywait(sem)) {
		int r, priv = sem->__val[2];
		a_inc(sem->__val+1);
		a_cas(sem->__val, 0, 0x80000000);
		pthread_cleanup_push(cleanup, (void *)(sem->__val+1));
		r = raw_clockwait
			? sem_futex_wait_cp(sem->__val, 0x80000000, clk, at, priv)
			: __timedwait_cp(sem->__val, 0x80000000, clk, at, priv);
		pthread_cleanup_pop(1);
		if (r) {
			errno = r;
			return -1;
		}
	}
	errno = saved_errno;
	return 0;
}

int sem_timedwait(sem_t *restrict sem, const struct timespec *restrict at)
{
	return do_sem_wait(sem, CLOCK_REALTIME, at, 0);
}

int sem_clockwait(sem_t *restrict sem, clockid_t clk, const struct timespec *restrict at)
{
	if ((clk != CLOCK_REALTIME && clk != CLOCK_MONOTONIC)
	 || !at || (unsigned long)at->tv_nsec >= 1000000000UL) {
		errno = EINVAL;
		return -1;
	}
	return do_sem_wait(sem, clk, at, 1);
}
