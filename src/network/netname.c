#define _GNU_SOURCE
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include "lock.h"
#include "netdb_ent.h"

static FILE *nf;
static char *p_line;
static size_t p_cap;
static size_t p_ntok;
static size_t p_end;
static int p_valid;

static struct netent leg_ne;
static char *leg_buf;
static size_t leg_cap;

static volatile int nets_lock[1];

static int parse_net_addr(const char *s, uint32_t *out)
{
	uint32_t val = 0;
	int parts = 0;

	if (!s || !*s)
		return 0;
	while (*s) {
		char *end;
		unsigned long oct;
		if (*s < '0' || *s > '9')
			return 0;
		oct = strtoul(s, &end, 0);
		if (end == s || oct > 255 || parts >= 4)
			return 0;
		val = (val << 8) | (uint32_t)oct;
		parts++;
		if (*end == 0)
			break;
		if (*end != '.' || end[1] == 0)
			return 0;
		s = end + 1;
	}
	if (parts <= 0)
		return 0;
	if (parts < 4)
		val <<= 8 * (4 - parts);
	*out = val;
	return 1;
}

static int pack_net_line(char *line, size_t ntok, size_t end_off,
	struct netent *ne, char *buf, size_t buflen, struct netent **res)
{
	size_t pos = 0, align, i, nalias, str_bytes;
	char *name, *addr_tok, *dst;
	uint32_t net_val;

	if (ntok < 2)
		return -1;
	name = netdb_next_tok(line, end_off, &pos);
	addr_tok = netdb_next_tok(line, end_off, &pos);
	if (!name || !addr_tok || !parse_net_addr(addr_tok, &net_val))
		return -1;

	nalias = ntok - 2;
	str_bytes = strlen(name) + 1;
	{
		size_t tpos = pos;
		for (i = 0; i < nalias; i++) {
			char *a = netdb_next_tok(line, end_off, &tpos);
			str_bytes += strlen(a) + 1;
		}
	}

	if (!netdb_buf_fits(buf, buflen, nalias + 1, str_bytes, &align))
		return ERANGE;

	ne->n_aliases = (char **)(buf + align);
	dst = buf + align + (nalias + 1) * sizeof(char *);

	{
		size_t nl = strlen(name) + 1;
		ne->n_name = dst;
		memcpy(dst, name, nl);
		dst += nl;
	}
	for (i = 0; i < nalias; i++) {
		char *a = netdb_next_tok(line, end_off, &pos);
		size_t al = strlen(a) + 1;
		ne->n_aliases[i] = dst;
		memcpy(dst, a, al);
		dst += al;
	}
	ne->n_aliases[nalias] = 0;
	ne->n_addrtype = AF_INET;
	ne->n_net = net_val;
	*res = ne;
	return 0;
}

static void reset_nets_unlocked(int close_stream)
{
	if (close_stream && nf) {
		fclose(nf);
		nf = 0;
	} else if (nf) {
		rewind(nf);
	}
	free(p_line);
	p_line = 0;
	p_cap = 0;
	p_ntok = 0;
	p_end = 0;
	p_valid = 0;
}

void setnetent(int stayopen)
{
	int cs;
	(void)stayopen;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(nets_lock);
	reset_nets_unlocked(0);
	if (!nf)
		nf = fopen("/etc/networks", "rbe");
	UNLOCK(nets_lock);
	pthread_setcancelstate(cs, 0);
}

void endnetent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(nets_lock);
	reset_nets_unlocked(1);
	UNLOCK(nets_lock);
	pthread_setcancelstate(cs, 0);
}

int getnetent_r(struct netent *restrict result_buf, char *restrict buf,
	size_t buflen, struct netent **restrict result, int *restrict h_errnop)
{
	int cs, rv;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(nets_lock);

	for (;;) {
		if (!p_valid) {
			if (!nf)
				nf = fopen("/etc/networks", "rbe");
			if (!nf) {
				rv = ENOENT;
				goto out_eof;
			}
			for (;;) {
				ssize_t l = getline(&p_line, &p_cap, nf);
				if (l < 0) {
					rv = ferror(nf) ? errno : ENOENT;
					if (!rv) rv = ENOENT;
					goto out_eof;
				}
				p_ntok = netdb_split_line(p_line, &p_end);
				if (p_ntok >= 2) {
					size_t tpos = 0;
					char *n0 = netdb_next_tok(p_line, p_end, &tpos);
					char *n1 = netdb_next_tok(p_line, p_end, &tpos);
					uint32_t dummy;
					if (n0 && n1 && parse_net_addr(n1, &dummy)) {
						p_valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_net_line(p_line, p_ntok, p_end, result_buf, buf, buflen, result);
		if (rv == ERANGE) {
			UNLOCK(nets_lock);
			pthread_setcancelstate(cs, 0);
			errno = ERANGE;
			return ERANGE;
		}
		p_valid = 0;
		if (rv == 0) {
			UNLOCK(nets_lock);
			pthread_setcancelstate(cs, 0);
			return 0;
		}
	}

out_eof:
	UNLOCK(nets_lock);
	pthread_setcancelstate(cs, 0);
	if (h_errnop)
		*h_errnop = HOST_NOT_FOUND;
	errno = rv;
	return rv;
}

int getnetbyname_r(const char *restrict name, struct netent *restrict result_buf,
	char *restrict buf, size_t buflen, struct netent **restrict result, int *restrict h_errnop)
{
	FILE *lf;
	char *line = 0;
	size_t cap = 0;
	int cs, rv = ENOENT;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;
	if (!name) {
		if (h_errnop) *h_errnop = HOST_NOT_FOUND;
		errno = ENOENT;
		return ENOENT;
	}

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	lf = fopen("/etc/networks", "rbe");
	if (lf) {
		ssize_t l;
		while ((l = getline(&line, &cap, lf)) >= 0) {
			size_t end_off, ntok, pos = 0, i;
			char *n0, *n1;
			uint32_t dummy;
			int matched = 0;
			ntok = netdb_split_line(line, &end_off);
			if (ntok < 2) continue;
			n0 = netdb_next_tok(line, end_off, &pos);
			n1 = netdb_next_tok(line, end_off, &pos);
			if (!n0 || !n1 || !parse_net_addr(n1, &dummy)) continue;
			if (!strcmp(n0, name)) matched = 1;
			for (i = 2; !matched && i < ntok; i++) {
				char *a = netdb_next_tok(line, end_off, &pos);
				if (a && !strcmp(a, name)) matched = 1;
			}
			if (matched) {
				rv = pack_net_line(line, ntok, end_off, result_buf, buf, buflen, result);
				break;
			}
		}
		free(line);
		fclose(lf);
	}
	pthread_setcancelstate(cs, 0);

	if (rv == 0)
		return 0;
	if (rv != ERANGE && h_errnop)
		*h_errnop = HOST_NOT_FOUND;
	errno = rv;
	return rv;
}

int getnetbyaddr_r(uint32_t net, int type, struct netent *restrict result_buf,
	char *restrict buf, size_t buflen, struct netent **restrict result, int *restrict h_errnop)
{
	FILE *lf;
	char *line = 0;
	size_t cap = 0;
	int cs, rv = ENOENT;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;
	if (type != AF_INET && type != 0) {
		if (h_errnop) *h_errnop = HOST_NOT_FOUND;
		errno = ENOENT;
		return ENOENT;
	}

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	lf = fopen("/etc/networks", "rbe");
	if (lf) {
		ssize_t l;
		while ((l = getline(&line, &cap, lf)) >= 0) {
			size_t end_off, ntok, pos = 0;
			char *n0, *n1;
			uint32_t parsed_net;
			ntok = netdb_split_line(line, &end_off);
			if (ntok < 2) continue;
			n0 = netdb_next_tok(line, end_off, &pos);
			n1 = netdb_next_tok(line, end_off, &pos);
			if (!n0 || !n1 || !parse_net_addr(n1, &parsed_net)) continue;
			if (parsed_net == net) {
				rv = pack_net_line(line, ntok, end_off, result_buf, buf, buflen, result);
				break;
			}
		}
		free(line);
		fclose(lf);
	}
	pthread_setcancelstate(cs, 0);

	if (rv == 0)
		return 0;
	if (rv != ERANGE && h_errnop)
		*h_errnop = HOST_NOT_FOUND;
	errno = rv;
	return rv;
}

static struct netent *net_alloc_wrap(int mode, const char *name, uint32_t net, int type)
{
	struct netent *res = 0;
	int err = 0;
	if (!leg_buf) {
		leg_cap = 256;
		leg_buf = malloc(leg_cap);
		if (!leg_buf) { leg_cap = 0; return 0; }
	}
	for (;;) {
		int rv = mode == 0 ? getnetent_r(&leg_ne, leg_buf, leg_cap, &res, &err)
		       : mode == 1 ? getnetbyname_r(name, &leg_ne, leg_buf, leg_cap, &res, &err)
		                   : getnetbyaddr_r(net, type, &leg_ne, leg_buf, leg_cap, &res, &err);
		if (rv == 0) return res;
		if (rv != ERANGE) return 0;
		if (leg_cap > SIZE_MAX / 2) return 0;
		char *nb = realloc(leg_buf, leg_cap * 2);
		if (!nb) return 0;
		leg_buf = nb;
		leg_cap *= 2;
	}
}

struct netent *getnetent(void)
{
	return net_alloc_wrap(0, 0, 0, 0);
}

struct netent *getnetbyname(const char *name)
{
	return net_alloc_wrap(1, name, 0, 0);
}

struct netent *getnetbyaddr(uint32_t net, int type)
{
	return net_alloc_wrap(2, 0, net, type);
}
