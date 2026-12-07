#define _GNU_SOURCE
#include "pwf.h"
#include <pthread.h>

int fgetspent_r(FILE *restrict f, struct spwd *restrict sp, char *restrict buf, size_t size, struct spwd **restrict res)
{
	int rv = ENOENT;
	int cs;
	long pos;

	if (!res) return errno = EINVAL;
	*res = 0;
	if (!f || !sp || (!buf && size)) return errno = EINVAL;
	if (size < 2) return errno = ERANGE;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	flockfile(f);

	for (;;) {
		size_t k;
		int maxread = size > (size_t)INT_MAX ? INT_MAX : (int)size;

		int saved_errno = errno;
		pos = ftell(f);
		if (pos < 0)
			errno = saved_errno;
		if (!fgets(buf, maxread, f)) {
			rv = ferror(f) ? (errno ? errno : EIO) : ENOENT;
			break;
		}
		k = strlen(buf);
		if (k == 0) {
			rv = ENOENT;
			break;
		}
		if (buf[k - 1] != '\n') {
			int nextc = getc(f);
			if (nextc != EOF || k + 1 >= size) {
				if (pos >= 0) fseek(f, pos, SEEK_SET);
				else if (nextc != EOF) ungetc(nextc, f);
				rv = ERANGE;
				break;
			}
			buf[k] = '\n';
			buf[k + 1] = 0;
		}

		if (__parsespent(buf, sp) < 0)
			continue;

		*res = sp;
		rv = 0;
		break;
	}

	funlockfile(f);
	pthread_setcancelstate(cs, 0);
	if (rv) errno = rv;
	return rv;
}
