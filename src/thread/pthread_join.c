#define _GNU_SOURCE
#include "pthread_impl.h"
#include <sys/mman.h>

static void dummy1(pthread_t t)
{
}
weak_alias(dummy1, __tl_sync);

static int pthread_clockjoin_impl(pthread_t t, void **res,
	clockid_t clk, const struct timespec *at)
{
	int state, cs, r = 0;
	if (clk != CLOCK_REALTIME && clk != CLOCK_MONOTONIC)
		return EINVAL;
	if (at && (unsigned long)at->tv_nsec >= 1000000000UL)
		return EINVAL;
	if (t == __pthread_self())
		return EDEADLK;
	__pthread_testcancel();
	__pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	if (cs == PTHREAD_CANCEL_ENABLE) __pthread_setcancelstate(cs, 0);
	while ((state = t->detach_state) && r != ETIMEDOUT && r != EINVAL) {
		if (state >= DT_DETACHED) a_crash();
		r = __timedwait_cp(&t->detach_state, state, clk, at, 1);
	}
	__pthread_setcancelstate(cs, 0);
	if (r == ETIMEDOUT || r == EINVAL) return r;
	__tl_sync(t);
	if (res) *res = t->result;
	if (t->map_base) __munmap(t->map_base, t->map_size);
	return 0;
}

static int __pthread_timedjoin_np(pthread_t t, void **res, const struct timespec *at)
{
	return pthread_clockjoin_impl(t, res, CLOCK_REALTIME, at);
}

static int __pthread_clockjoin_np(pthread_t t, void **res, clockid_t clk, const struct timespec *at)
{
	return pthread_clockjoin_impl(t, res, clk, at);
}

int __pthread_join(pthread_t t, void **res)
{
	return __pthread_timedjoin_np(t, res, 0);
}

static int __pthread_tryjoin_np(pthread_t t, void **res)
{
	return t->detach_state==DT_JOINABLE ? EBUSY : __pthread_join(t, res);
}

weak_alias(__pthread_tryjoin_np, pthread_tryjoin_np);
weak_alias(__pthread_timedjoin_np, pthread_timedjoin_np);
weak_alias(__pthread_clockjoin_np, pthread_clockjoin_np);
weak_alias(__pthread_join, pthread_join);
