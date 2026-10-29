#define _GNU_SOURCE
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include "pthread_impl.h"
#include "lock.h"
#include "syscall.h"

int pthread_sigqueue(pthread_t t, int sig, const union sigval value)
{
	siginfo_t si;
	sigset_t set;
	int r;

	__block_all_sigs(&set);
	LOCK(t->killlock);
	if (t->tid <= 0) {
		r = ESRCH;
	} else if ((unsigned)sig >= _NSIG ||
	           sig == SIGTIMER || sig == SIGCANCEL || sig == SIGSYNCCALL) {
		r = EINVAL;
	} else {
		memset(&si, 0, sizeof si);
		si.si_signo = sig;
		si.si_code = SI_QUEUE;
		si.si_pid = getpid();
		si.si_uid = getuid();
		si.si_value = value;
		r = -__syscall(SYS_rt_tgsigqueueinfo, si.si_pid, t->tid, sig, &si);
	}
	UNLOCK(t->killlock);
	__restore_sigs(&set);
	return r;
}
