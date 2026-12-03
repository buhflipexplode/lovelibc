#include "time32.h"
#define _ISOC23_SOURCE
#include <time.h>

int __timespec_getres_time32(struct timespec32 *ts32, int base)
{
	struct timespec ts;
	int r = timespec_getres(ts32 ? &ts : 0, base);
	if (r && ts32) {
		ts32->tv_sec = ts.tv_sec;
		ts32->tv_nsec = ts.tv_nsec;
	}
	return r;
}
