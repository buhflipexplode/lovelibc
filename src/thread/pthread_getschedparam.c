#include "pthread_impl.h"
#include "lock.h"

int pthread_getschedparam(pthread_t t, int *restrict policy, struct sched_param *restrict param)
{
	int r, pol;
	sigset_t set;
	if (t == __pthread_self()) {
		r = -__syscall(SYS_sched_getparam, 0, param);
		if (!r) {
			pol = __syscall(SYS_sched_getscheduler, 0);
			if (pol < 0) r = -pol;
			else *policy = pol;
		}
		return r;
	}
	__block_app_sigs(&set);
	LOCK(t->killlock);
	if (!t->tid) {
		r = ESRCH;
	} else {
		r = -__syscall(SYS_sched_getparam, t->tid, param);
		if (!r) {
			pol = __syscall(SYS_sched_getscheduler, t->tid);
			if (pol < 0) r = -pol;
			else *policy = pol;
		}
	}
	UNLOCK(t->killlock);
	__restore_sigs(&set);
	return r;
}
