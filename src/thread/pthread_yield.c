#include "pthread_impl.h"
#include "syscall.h"

int pthread_yield(void)
{
	int r = __syscall(SYS_sched_yield);
	return r < 0 ? -r : 0;
}
