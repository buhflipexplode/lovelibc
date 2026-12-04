#include <time.h>
#include "syscall.h"

int nanosleep(const struct timespec *req, struct timespec *rem)
{
	return __syscall_ret(-__clock_nanosleep(CLOCK_REALTIME, 0, req, rem));
}

#if _REDIR_TIME64
extern __typeof(nanosleep) __nanosleep64 __attribute__((__weak__, __alias__("__nanosleep_time64")));
#endif
