#define _GNU_SOURCE
#include "pwf.h"
#include <pthread.h>

static unsigned atou(char **s)
{
	unsigned x;
	for (x = 0; (unsigned)(**s - '0') < 10U; ++*s) x = 10 * x + (**s - '0');
	return x;
}

int fgetpwent_r(FILE *restrict f, struct passwd *restrict pw, char *restrict buf, size_t size, struct passwd **restrict res)
{
	int rv = ENOENT;
	int cs;
	long pos;

	if (!res) return errno = EINVAL;
	*res = 0;
	if (!f || !pw || (!buf && size)) return errno = EINVAL;
	if (size < 2) return errno = ERANGE;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	flockfile(f);

	for (;;) {
		size_t k;
		char *s;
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
			if (nextc != EOF) {
				if (pos >= 0) fseek(f, pos, SEEK_SET);
				else ungetc(nextc, f);
				rv = ERANGE;
				break;
			}
		} else {
			buf[k - 1] = 0;
		}

		s = buf;
		pw->pw_name = s++;
		if (!(s = strchr(s, ':'))) continue;

		*s++ = 0; pw->pw_passwd = s;
		if (!(s = strchr(s, ':'))) continue;

		*s++ = 0; pw->pw_uid = atou(&s);
		if (*s != ':') continue;

		*s++ = 0; pw->pw_gid = atou(&s);
		if (*s != ':') continue;

		*s++ = 0; pw->pw_gecos = s;
		if (!(s = strchr(s, ':'))) continue;

		*s++ = 0; pw->pw_dir = s;
		if (!(s = strchr(s, ':'))) continue;

		*s++ = 0; pw->pw_shell = s;
		*res = pw;
		rv = 0;
		break;
	}

	funlockfile(f);
	pthread_setcancelstate(cs, 0);
	if (rv) errno = rv;
	return rv;
}
