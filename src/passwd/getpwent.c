#include "pwf.h"
#include "lock.h"
#include <pthread.h>

static FILE *f;
static char *line;
static struct passwd pw;
static size_t size;

static char *p_line;
static size_t p_size;
static struct passwd p_pw;
static int p_valid;

static volatile int lock[1];

void setpwent()
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(lock);
	if (f) fclose(f);
	f = 0;
	free(p_line);
	p_line = 0;
	p_size = 0;
	p_valid = 0;
	UNLOCK(lock);
	pthread_setcancelstate(cs, 0);
}

weak_alias(setpwent, endpwent);

struct passwd *getpwent()
{
	struct passwd *res;
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(lock);
	if (p_valid) {
		free(line);
		line = p_line;
		size = p_size;
		pw = p_pw;
		p_line = 0;
		p_size = 0;
		p_valid = 0;
		UNLOCK(lock);
		pthread_setcancelstate(cs, 0);
		return &pw;
	}
	if (!f) f = fopen("/etc/passwd", "rbe");
	if (!f) {
		UNLOCK(lock);
		pthread_setcancelstate(cs, 0);
		return 0;
	}
	__getpwent_a(f, &pw, &line, &size, &res);
	UNLOCK(lock);
	pthread_setcancelstate(cs, 0);
	return res;
}

int getpwent_r(struct passwd *restrict resultbuf, char *restrict buffer, size_t buflen, struct passwd **restrict result)
{
	struct passwd *tmp;
	size_t used;
	int rv = 0;
	int cs;

	if (!result) return EINVAL;
	*result = 0;
	if (!resultbuf) return EINVAL;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(lock);

	if (!p_valid) {
		if (!f) f = fopen("/etc/passwd", "rbe");
		if (!f) {
			rv = ENOENT;
			goto out_err;
		}
		rv = __getpwent_a(f, &p_pw, &p_line, &p_size, &tmp);
		if (!tmp) {
			if (!rv) rv = ENOENT;
			goto out_err;
		}
		p_valid = 1;
	}

	used = (size_t)(p_pw.pw_shell + strlen(p_pw.pw_shell) + 1 - p_line);
	if (buflen < used) {
		rv = ERANGE;
		goto out_err;
	}

	memcpy(buffer, p_line, used);
	*resultbuf = p_pw;
	resultbuf->pw_name = p_pw.pw_name - p_line + buffer;
	resultbuf->pw_passwd = p_pw.pw_passwd - p_line + buffer;
	resultbuf->pw_gecos = p_pw.pw_gecos - p_line + buffer;
	resultbuf->pw_dir = p_pw.pw_dir - p_line + buffer;
	resultbuf->pw_shell = p_pw.pw_shell - p_line + buffer;
	p_valid = 0;
	*result = resultbuf;

	UNLOCK(lock);
	pthread_setcancelstate(cs, 0);
	return 0;

out_err:
	UNLOCK(lock);
	pthread_setcancelstate(cs, 0);
	errno = rv;
	return rv;
}

struct passwd *getpwuid(uid_t uid)
{
	struct passwd *res;
	__getpw_a(0, uid, &pw, &line, &size, &res);
	return res;
}

struct passwd *getpwnam(const char *name)
{
	struct passwd *res;
	__getpw_a(name, 0, &pw, &line, &size, &res);
	return res;
}
