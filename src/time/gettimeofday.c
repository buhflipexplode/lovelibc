#include <time.h>
#include <sys/time.h>
#include "syscall.h"

int gettimeofday(struct timeval *restrict tv, void *restrict tz)
{
	struct timespec ts;
	if (!tv) return 0;
	clock_gettime(CLOCK_REALTIME, &ts);
	tv->tv_sec = ts.tv_sec;
	tv->tv_usec = (int)ts.tv_nsec / 1000;
	return 0;
}

#if _REDIR_TIME64
extern __typeof(gettimeofday) __gettimeofday64 __attribute__((__weak__, __alias__("__gettimeofday_time64")));
#endif
