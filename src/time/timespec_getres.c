#define _POSIX_C_SOURCE 200809L
#define _ISOC23_SOURCE
#include <time.h>

int timespec_getres(struct timespec *ts, int base)
{
	clockid_t clk;
	switch (base) {
	case TIME_UTC: clk = CLOCK_REALTIME; break;
	case TIME_MONOTONIC: clk = CLOCK_MONOTONIC; break;
	case TIME_ACTIVE: clk = CLOCK_PROCESS_CPUTIME_ID; break;
	case TIME_THREAD_ACTIVE: clk = CLOCK_THREAD_CPUTIME_ID; break;
	default: return 0;
	}
	if (!ts)
		return base;
	return clock_getres(clk, ts) < 0 ? 0 : base;
}
