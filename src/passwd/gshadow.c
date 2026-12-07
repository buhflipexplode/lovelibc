#define _GNU_SOURCE
#include <gshadow.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "lock.h"

static volatile int sg_lock[1];
static FILE *sg_fp;
static char *sg_static_buf;
static size_t sg_static_cap;
static struct sgrp sg_static_ent;

static size_t count_csv(const char *p, const char *end)
{
	size_t n = 0;
	while (p < end) {
		const char *q = p;
		while (q < end && *q != ',')
			q++;
		if (q > p)
			n++;
		p = (q < end) ? q + 1 : end;
	}
	return n;
}

static void split_csv(char *p, char *end, char **out)
{
	size_t i = 0;
	while (p < end) {
		char *q = p;
		while (q < end && *q != ',')
			q++;
		if (q > p) {
			if (q < end)
				*q = '\0';
			out[i++] = p;
		}
		p = (q < end) ? q + 1 : end;
	}
	out[i] = 0;
}

static int parse_sgrp_line(const char *src, struct sgrp *sg, char *buf,
                           size_t buflen, struct sgrp **res)
{
	size_t len;
	const char *end, *c1, *c2, *c3;
	size_t nadm, nmem, align, ptr_bytes, need;
	char **ptrs;
	char *dst;

	if (!res)
		return errno = EINVAL;
	*res = 0;
	if (!src || !sg || (!buf && buflen))
		return errno = EINVAL;

	len = strlen(src);
	while (len > 0 && src[len - 1] == '\n')
		len--;
	end = src + len;

	c1 = memchr(src, ':', len);
	if (!c1 || c1 == src)
		return errno = EINVAL;
	c2 = memchr(c1 + 1, ':', (size_t)(end - (c1 + 1)));
	if (!c2)
		return errno = EINVAL;
	c3 = memchr(c2 + 1, ':', (size_t)(end - (c2 + 1)));
	if (!c3)
		return errno = EINVAL;
	if (memchr(c3 + 1, ':', (size_t)(end - (c3 + 1))))
		return errno = EINVAL;

	nadm = count_csv(c2 + 1, c3);
	nmem = count_csv(c3 + 1, end);
	size_t nptrs = (nadm + 1) + (nmem + 1);

	align = (-(uintptr_t)buf) & (sizeof(char *) - 1);
	if (buflen < align || nptrs > (buflen - align) / sizeof(char *) ||
	    buflen - align - nptrs * sizeof(char *) < len + 1)
		return errno = ERANGE;

	ptrs = (char **)(buf + align);
	dst = (char *)(ptrs + nptrs);
	memcpy(dst, src, len);
	dst[len] = '\0';

	dst[c1 - src] = '\0';
	dst[c2 - src] = '\0';
	dst[c3 - src] = '\0';

	sg->sg_namp = dst;
	sg->sg_passwd = dst + (c1 - src) + 1;
	sg->sg_adm = ptrs;
	sg->sg_mem = ptrs + nadm + 1;
	split_csv(dst + (c2 - src) + 1, dst + (c3 - src), sg->sg_adm);
	split_csv(dst + (c3 - src) + 1, dst + len, sg->sg_mem);

	*res = sg;
	return 0;
}

int sgetsgent_r(const char *s, struct sgrp *sg, char *buf, size_t buflen,
                struct sgrp **res)
{
	return parse_sgrp_line(s, sg, buf, buflen, res);
}

int fgetsgent_r(FILE *f, struct sgrp *sg, char *buf, size_t buflen,
                struct sgrp **res)
{
	char *line = 0;
	size_t cap = 0;
	ssize_t nread;
	int cs, rv = ENOENT;

	if (!res)
		return errno = EINVAL;
	*res = 0;
	if (!f || !sg || (!buf && buflen))
		return errno = EINVAL;

	flockfile(f);
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);

	for (;;) {
		int saved_errno = errno;
		off_t pos = ftello(f);
		size_t i = 0;
		if (pos < 0)
			errno = saved_errno;
		nread = getline(&line, &cap, f);
		if (nread < 0) {
			rv = ferror(f) ? EIO : ENOENT;
			break;
		}
		while (i < (size_t)nread && (line[i] == ' ' || line[i] == '\t' || line[i] == '\n'))
			i++;
		if (i == (size_t)nread || line[i] == '#')
			continue;
		rv = parse_sgrp_line(line, sg, buf, buflen, res);
		if (rv == ERANGE && pos >= 0)
			fseeko(f, pos, SEEK_SET);
		if (rv == EINVAL)
			continue;
		break;
	}

	free(line);
	pthread_setcancelstate(cs, 0);
	funlockfile(f);
	if (rv)
		errno = rv;
	return rv;
}

void setsgent(void)
{
	LOCK(sg_lock);
	if (sg_fp)
		rewind(sg_fp);
	else
		sg_fp = fopen(_PATH_GSHADOW, "rbe");
	UNLOCK(sg_lock);
}

void endsgent(void)
{
	LOCK(sg_lock);
	if (sg_fp) {
		fclose(sg_fp);
		sg_fp = 0;
	}
	UNLOCK(sg_lock);
}

int getsgent_r(struct sgrp *sg, char *buf, size_t buflen, struct sgrp **res)
{
	int rv;

	if (!res)
		return errno = EINVAL;
	*res = 0;

	LOCK(sg_lock);
	if (!sg_fp)
		sg_fp = fopen(_PATH_GSHADOW, "rbe");
	if (!sg_fp) {
		rv = errno ? errno : ENOENT;
		UNLOCK(sg_lock);
		return errno = rv;
	}
	rv = fgetsgent_r(sg_fp, sg, buf, buflen, res);
	UNLOCK(sg_lock);
	return rv;
}

int getsgnam_r(const char *name, struct sgrp *sg, char *buf, size_t buflen,
               struct sgrp **res)
{
	FILE *f;
	char *line = 0;
	size_t cap = 0, nlen;
	ssize_t nread;
	int cs, rv = ENOENT;

	if (!res)
		return errno = EINVAL;
	*res = 0;
	if (!name || !*name || strchr(name, '/') || strchr(name, ':') || !sg || (!buf && buflen))
		return errno = EINVAL;

	nlen = strlen(name);
	f = fopen(_PATH_GSHADOW, "rbe");
	if (!f) {
		int e = errno ? errno : ENOENT;
		return errno = e;
	}

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	while ((nread = getline(&line, &cap, f)) >= 0) {
		if ((size_t)nread > nlen && strncmp(line, name, nlen) == 0 && line[nlen] == ':') {
			rv = parse_sgrp_line(line, sg, buf, buflen, res);
			break;
		}
	}
	free(line);
	fclose(f);
	pthread_setcancelstate(cs, 0);
	if (rv)
		errno = rv;
	return rv;
}

static int ensure_static_buf(size_t new_cap)
{
	char *nbuf = realloc(sg_static_buf, new_cap);
	if (!nbuf)
		return -1;
	sg_static_buf = nbuf;
	sg_static_cap = new_cap;
	return 0;
}

static struct sgrp *call_with_static_buf(int kind, const void *arg)
{
	struct sgrp *res = 0;
	size_t cap;
	int rv;

	LOCK(sg_lock);
	if (sg_static_cap == 0 && ensure_static_buf(1024) < 0) {
		UNLOCK(sg_lock);
		errno = ENOMEM;
		return 0;
	}
	for (;;) {
		cap = sg_static_cap;
		if (kind == 0) {
			if (!sg_fp)
				sg_fp = fopen(_PATH_GSHADOW, "rbe");
			rv = sg_fp ? fgetsgent_r(sg_fp, &sg_static_ent, sg_static_buf, cap, &res)
			           : (errno ? errno : ENOENT);
		} else if (kind == 1) {
			rv = fgetsgent_r((FILE *)arg, &sg_static_ent, sg_static_buf, cap, &res);
		} else if (kind == 2) {
			rv = sgetsgent_r((const char *)arg, &sg_static_ent, sg_static_buf, cap, &res);
		} else {
			rv = getsgnam_r((const char *)arg, &sg_static_ent, sg_static_buf, cap, &res);
		}
		if (rv != ERANGE)
			break;
		if (cap >= (1U << 20) || ensure_static_buf(cap * 2) < 0) {
			res = 0;
			rv = ENOMEM;
			break;
		}
	}
	UNLOCK(sg_lock);
	if (rv)
		errno = rv;
	return res;
}

struct sgrp *getsgent(void)
{
	return call_with_static_buf(0, 0);
}

struct sgrp *fgetsgent(FILE *f)
{
	return call_with_static_buf(1, f);
}

struct sgrp *sgetsgent(const char *s)
{
	return call_with_static_buf(2, s);
}

struct sgrp *getsgnam(const char *name)
{
	return call_with_static_buf(3, name);
}

static int valid_sg_field(const char *s, int check_comma)
{
	for (; *s; s++) {
		if (*s == ':' || *s == '\n' || *s == '\r')
			return 0;
		if (check_comma && *s == ',')
			return 0;
	}
	return 1;
}

int putsgent(const struct sgrp *sg, FILE *f)
{
	size_t i;
	int r;

	if (!sg || !f || !sg->sg_namp || !*sg->sg_namp || !valid_sg_field(sg->sg_namp, 1))
		return errno = EINVAL, -1;
	if (sg->sg_passwd && !valid_sg_field(sg->sg_passwd, 0))
		return errno = EINVAL, -1;
	if (sg->sg_adm) {
		for (i = 0; sg->sg_adm[i]; i++)
			if (!valid_sg_field(sg->sg_adm[i], 1))
				return errno = EINVAL, -1;
	}
	if (sg->sg_mem) {
		for (i = 0; sg->sg_mem[i]; i++)
			if (!valid_sg_field(sg->sg_mem[i], 1))
				return errno = EINVAL, -1;
	}

	flockfile(f);
	r = fprintf(f, "%s:%s:", sg->sg_namp, sg->sg_passwd ? sg->sg_passwd : "");
	if (r < 0)
		goto done;
	if (sg->sg_adm) {
		for (i = 0; sg->sg_adm[i]; i++)
			if ((r = fprintf(f, "%s%s", i ? "," : "", sg->sg_adm[i])) < 0)
				goto done;
	}
	if ((r = fputc(':', f)) < 0)
		goto done;
	if (sg->sg_mem) {
		for (i = 0; sg->sg_mem[i]; i++)
			if ((r = fprintf(f, "%s%s", i ? "," : "", sg->sg_mem[i])) < 0)
				goto done;
	}
	r = fputc('\n', f);
done:
	funlockfile(f);
	return r < 0 ? -1 : 0;
}
