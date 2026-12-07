#include <string.h>
#include <errno.h>

hidden size_t __fmt_unknown_err(int e, char *buf, size_t len);
const char *__strerrordesc_np(int e);

/*
 * Format unrecognized errnos into stack `tmp` rather than calling strerror(),
 * whose fallback buffer in strerror.c is shared static storage and not thread-safe.
 */
int strerror_r(int err, char *buf, size_t buflen)
{
	char tmp[48];
	const char *msg;
	if (err != 0 && !__strerrordesc_np(err)) {
		__fmt_unknown_err(err, tmp, sizeof tmp);
		msg = tmp;
	} else {
		msg = strerror(err);
	}
	size_t l = strlen(msg);
	if (l >= buflen) {
		if (buflen) {
			memcpy(buf, msg, buflen - 1);
			buf[buflen - 1] = 0;
		}
		return ERANGE;
	}
	memcpy(buf, msg, l + 1);
	return 0;
}

weak_alias(strerror_r, __xpg_strerror_r);

/* Non-POSIX char*-returning variant selected under _GNU_SOURCE / versioned ABI. */
char *__gnu_strerror_r(int err, char *buf, size_t buflen)
{
	if (!buf || !buflen)
		return strerror(err);
	(void)strerror_r(err, buf, buflen);
	return buf;
}
