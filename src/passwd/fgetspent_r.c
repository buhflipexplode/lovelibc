#define _GNU_SOURCE
#include "pwf.h"
#include <pthread.h>

int fgetspent_r(FILE *restrict f, struct spwd *restrict sp, char *restrict buf, size_t size, struct spwd **restrict res)
{
	int rv = ENOENT;
	int cs;

	if (!res)
		return errno = EINVAL;
	*res = 0;
	if (!f || !sp || (!buf && size))
		return errno = EINVAL;
	if (size < 2)
		return errno = ERANGE;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	flockfile(f);

	for (;;) {
		/* __parsespent expects a trailing '\n' sentinel at the end of the line. */
		rv = pwf_read_bounded_line(f, buf, size, 1);
		if (rv != 0)
			break;
		if (__parsespent(buf, sp) < 0)
			continue;
		*res = sp;
		rv = 0;
		break;
	}

	funlockfile(f);
	pthread_setcancelstate(cs, 0);
	if (rv)
		errno = rv;
	return rv;
}
