#include "pthread_impl.h"

static int rwlock_clockwrlock_impl(pthread_rwlock_t *restrict rw, clockid_t clk, const struct timespec *restrict at)
{
	int r, t;
	
	if (clk != CLOCK_REALTIME && clk != CLOCK_MONOTONIC)
		return EINVAL;

	r = pthread_rwlock_trywrlock(rw);
	if (r != EBUSY) return r;

	if (!rw->_rw_shared && (rw->_rw_lock & 0x7fffffff) == 0x7fffffff
	    && rw->_rw_owner == __pthread_self()->tid)
		return EDEADLK;

	int queued_wr = 0;
	if ((rw->_rw_kind & 0xff) == 2) {
		a_inc(&rw->_rw_wr_waiters);
		queued_wr = 1;
	}

	int spins = 100;
	while (spins-- && rw->_rw_lock && !rw->_rw_waiters) a_spin();

	while ((r=__pthread_rwlock_trywrlock(rw))==EBUSY) {
		if (!(r=rw->_rw_lock)) continue;
		t = r | 0x80000000;
		a_inc(&rw->_rw_waiters);
		a_cas(&rw->_rw_lock, r, t);
		r = __timedwait(&rw->_rw_lock, t, clk, at, rw->_rw_shared^128);
		a_dec(&rw->_rw_waiters);
		if (r && r != EINTR) break;
	}
	if (queued_wr && a_fetch_add(&rw->_rw_wr_waiters, -1) == 1)
		__wake(&rw->_rw_wr_waiters, -1, rw->_rw_shared^128);
	return r;
}

int __pthread_rwlock_timedwrlock(pthread_rwlock_t *restrict rw, const struct timespec *restrict at)
{
	return rwlock_clockwrlock_impl(rw, CLOCK_REALTIME, at);
}

int pthread_rwlock_clockwrlock(pthread_rwlock_t *restrict rw, clockid_t clk, const struct timespec *restrict at)
{
	if (clk != CLOCK_REALTIME && clk != CLOCK_MONOTONIC)
		return EINVAL;
	if (!at || (unsigned long)at->tv_nsec >= 1000000000UL)
		return EINVAL;
	return rwlock_clockwrlock_impl(rw, clk, at);
}

weak_alias(__pthread_rwlock_timedwrlock, pthread_rwlock_timedwrlock);
