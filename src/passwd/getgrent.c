#include "pwf.h"
#include "lock.h"
#include <pthread.h>
#include <stdint.h>

static FILE *f;
static char *line, **mem;
static struct group gr;

static char *p_line, **p_mem;
static size_t p_size, p_nmem;
static struct group p_gr;
static int p_valid;

static volatile int lock[1];

void setgrent()
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(lock);
	if (f) fclose(f);
	f = 0;
	free(p_line);
	free(p_mem);
	p_line = 0;
	p_mem = 0;
	p_size = 0;
	p_nmem = 0;
	p_valid = 0;
	UNLOCK(lock);
	pthread_setcancelstate(cs, 0);
}

weak_alias(setgrent, endgrent);

struct group *getgrent()
{
	struct group *res;
	size_t size=0, nmem=0;
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(lock);
	if (p_valid) {
		free(line);
		free(mem);
		line = p_line;
		mem = p_mem;
		gr = p_gr;
		p_line = 0;
		p_mem = 0;
		p_size = 0;
		p_nmem = 0;
		p_valid = 0;
		UNLOCK(lock);
		pthread_setcancelstate(cs, 0);
		return &gr;
	}
	if (!f) f = fopen("/etc/group", "rbe");
	if (!f) {
		UNLOCK(lock);
		pthread_setcancelstate(cs, 0);
		return 0;
	}
	__getgrent_a(f, &gr, &line, &size, &mem, &nmem, &res);
	UNLOCK(lock);
	pthread_setcancelstate(cs, 0);
	return res;
}

int getgrent_r(struct group *restrict resultbuf, char *restrict buffer, size_t buflen, struct group **restrict result)
{
	struct group *tmp;
	size_t align, nm, arr_bytes, str_bytes, n_name, n_pass, i;
	char *dst;
	int rv = 0;
	int cs;

	if (!result) return EINVAL;
	*result = 0;
	if (!resultbuf) return EINVAL;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(lock);

	if (!p_valid) {
		if (!f) f = fopen("/etc/group", "rbe");
		if (!f) {
			rv = ENOENT;
			goto out_err;
		}
		rv = __getgrent_a(f, &p_gr, &p_line, &p_size, &p_mem, &p_nmem, &tmp);
		if (!tmp) {
			if (!rv) rv = ENOENT;
			goto out_err;
		}
		p_valid = 1;
	}

	nm = 0;
	if (p_gr.gr_mem) {
		while (p_gr.gr_mem[nm]) nm++;
	}
	n_name = strlen(p_gr.gr_name) + 1;
	n_pass = strlen(p_gr.gr_passwd) + 1;
	str_bytes = n_name + n_pass;
	for (i = 0; i < nm; i++)
		str_bytes += strlen(p_gr.gr_mem[i]) + 1;

	align = -(uintptr_t)buffer & (sizeof(char *) - 1);
	arr_bytes = (nm + 1) * sizeof(char *);
	if (buflen < align || buflen - align < arr_bytes || buflen - align - arr_bytes < str_bytes) {
		rv = ERANGE;
		goto out_err;
	}

	resultbuf->gr_gid = p_gr.gr_gid;
	resultbuf->gr_mem = (char **)(buffer + align);
	dst = buffer + align + arr_bytes;

	resultbuf->gr_name = dst;
	memcpy(dst, p_gr.gr_name, n_name);
	dst += n_name;

	resultbuf->gr_passwd = dst;
	memcpy(dst, p_gr.gr_passwd, n_pass);
	dst += n_pass;

	for (i = 0; i < nm; i++) {
		size_t ml = strlen(p_gr.gr_mem[i]) + 1;
		resultbuf->gr_mem[i] = dst;
		memcpy(dst, p_gr.gr_mem[i], ml);
		dst += ml;
	}
	resultbuf->gr_mem[nm] = 0;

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

struct group *getgrgid(gid_t gid)
{
	struct group *res;
	size_t size=0, nmem=0;
	__getgr_a(0, gid, &gr, &line, &size, &mem, &nmem, &res);
	return res;
}

struct group *getgrnam(const char *name)
{
	struct group *res;
	size_t size=0, nmem=0;
	__getgr_a(name, 0, &gr, &line, &size, &mem, &nmem, &res);
	return res;
}
