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

/*
 * /etc/gshadow parser and serializer (name:passwd:admins:members).
 *
 * Caller-supplied scratch buffers are laid out as:
 *   [pointer-aligned sg_adm[] + NULL | sg_mem[] + NULL | NUL-split line copy]
 * On ERANGE, fgetsgent_r() rewinds seekable streams to the start of the entry
 * so the caller can grow its buffer and retry without losing the record.
 */

enum {
	SG_INIT_STATIC_CAP = 1024,
	SG_MAX_STATIC_CAP  = 1U << 20
};

enum sg_call_kind {
	SG_CALL_GETENT  = 0,
	SG_CALL_FGETENT = 1,
	SG_CALL_SGETENT = 2,
	SG_CALL_GETNAM  = 3
};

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
	if (!res)
		return errno = EINVAL;
	*res = 0;
	if (!src || !sg || (!buf && buflen))
		return errno = EINVAL;

	size_t len = strlen(src);
	while (len > 0 && src[len - 1] == '\n')
		len--;
	const char *end = src + len;

	const char *c1 = memchr(src, ':', len);
	if (!c1 || c1 == src)
		return errno = EINVAL;
	const char *c2 = memchr(c1 + 1, ':', (size_t)(end - (c1 + 1)));
	if (!c2)
		return errno = EINVAL;
	const char *c3 = memchr(c2 + 1, ':', (size_t)(end - (c2 + 1)));
	if (!c3 || memchr(c3 + 1, ':', (size_t)(end - (c3 + 1))))
		return errno = EINVAL;

	size_t nadm = count_csv(c2 + 1, c3);
	size_t nmem = count_csv(c3 + 1, end);
	size_t nptrs = (nadm + 1) + (nmem + 1);

	size_t align = (-(uintptr_t)buf) & (sizeof(char *) - 1);
	if (buflen < align || nptrs > (buflen - align) / sizeof(char *) ||
	    buflen - align - nptrs * sizeof(char *) < len + 1)
		return errno = ERANGE;

	char **ptrs = (char **)(buf + align);
	char *dst = (char *)(ptrs + nptrs);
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
		if (pos < 0)
			errno = saved_errno;

		ssize_t nread = getline(&line, &cap, f);
		if (nread < 0) {
			rv = ferror(f) ? EIO : ENOENT;
			break;
		}

		size_t i = 0;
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
	char *line = 0;
	size_t cap = 0;
	ssize_t nread;
	int cs, rv = ENOENT;

	if (!res)
		return errno = EINVAL;
	*res = 0;
	if (!name || !*name || strchr(name, '/') || strchr(name, ':') || !sg || (!buf && buflen))
		return errno = EINVAL;

	size_t nlen = strlen(name);
	FILE *f = fopen(_PATH_GSHADOW, "rbe");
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

static struct sgrp *call_with_static_buf(enum sg_call_kind kind, const void *arg)
{
	struct sgrp *res = 0;
	int rv;

	LOCK(sg_lock);
	if (sg_static_cap == 0 && ensure_static_buf(SG_INIT_STATIC_CAP) < 0) {
		UNLOCK(sg_lock);
		errno = ENOMEM;
		return 0;
	}
	for (;;) {
		size_t cap = sg_static_cap;
		switch (kind) {
		case SG_CALL_GETENT:
			if (!sg_fp)
				sg_fp = fopen(_PATH_GSHADOW, "rbe");
			rv = sg_fp ? fgetsgent_r(sg_fp, &sg_static_ent, sg_static_buf, cap, &res)
			           : (errno ? errno : ENOENT);
			break;
		case SG_CALL_FGETENT:
			rv = fgetsgent_r((FILE *)arg, &sg_static_ent, sg_static_buf, cap, &res);
			break;
		case SG_CALL_SGETENT:
			rv = sgetsgent_r((const char *)arg, &sg_static_ent, sg_static_buf, cap, &res);
			break;
		case SG_CALL_GETNAM:
		default:
			rv = getsgnam_r((const char *)arg, &sg_static_ent, sg_static_buf, cap, &res);
			break;
		}
		if (rv != ERANGE)
			break;
		if (cap >= SG_MAX_STATIC_CAP || ensure_static_buf(cap * 2) < 0) {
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
	return call_with_static_buf(SG_CALL_GETENT, 0);
}

struct sgrp *fgetsgent(FILE *f)
{
	return call_with_static_buf(SG_CALL_FGETENT, f);
}

struct sgrp *sgetsgent(const char *s)
{
	return call_with_static_buf(SG_CALL_SGETENT, s);
}

struct sgrp *getsgnam(const char *name)
{
	return call_with_static_buf(SG_CALL_GETNAM, name);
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

static int valid_sg_list(char *const *list)
{
	if (!list)
		return 1;
	for (size_t i = 0; list[i]; i++) {
		if (!valid_sg_field(list[i], 1))
			return 0;
	}
	return 1;
}

static int write_sg_list(FILE *f, char *const *list)
{
	if (!list)
		return 0;
	for (size_t i = 0; list[i]; i++) {
		if (fprintf(f, "%s%s", i ? "," : "", list[i]) < 0)
			return -1;
	}
	return 0;
}

int putsgent(const struct sgrp *sg, FILE *f)
{
	int r;

	if (!sg || !f || !sg->sg_namp || !*sg->sg_namp || !valid_sg_field(sg->sg_namp, 1) ||
	    (sg->sg_passwd && !valid_sg_field(sg->sg_passwd, 0)) ||
	    !valid_sg_list(sg->sg_adm) || !valid_sg_list(sg->sg_mem)) {
		errno = EINVAL;
		return -1;
	}

	flockfile(f);
	r = fprintf(f, "%s:%s:", sg->sg_namp, sg->sg_passwd ? sg->sg_passwd : "");
	if (r >= 0)
		r = write_sg_list(f, sg->sg_adm);
	if (r >= 0)
		r = fputc(':', f);
	if (r >= 0)
		r = write_sg_list(f, sg->sg_mem);
	if (r >= 0)
		r = fputc('\n', f);
	funlockfile(f);
	return r < 0 ? -1 : 0;
}
