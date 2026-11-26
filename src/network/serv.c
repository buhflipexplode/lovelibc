#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lock.h"
#include "netdb_ent.h"

static FILE *sf;
static char *p_line;
static size_t p_cap;
static size_t p_ntok;
static size_t p_end;
static int p_valid;

static struct servent leg_se;
static char *leg_buf;
static size_t leg_cap;

static volatile int servs_lock[1];

static int parse_port_proto(const char *s, int *port_out, const char **proto_out)
{
	char *slash;
	unsigned long port;
	if (!s || *s < '0' || *s > '9')
		return 0;
	errno = 0;
	port = strtoul(s, &slash, 10);
	if (errno || slash == s || *slash != '/' || port > 65535 || !slash[1])
		return 0;
	*port_out = htons((uint16_t)port);
	*proto_out = slash + 1;
	return 1;
}

static int pack_serv_line(char *line, size_t ntok, size_t end_off,
	struct servent *se, char *buf, size_t buflen, struct servent **res)
{
	size_t pos = 0, align, i, nalias, str_bytes;
	char *name, *pp_tok, *dst;
	const char *proto;
	int port_net;

	if (ntok < 2)
		return -1;
	name = netdb_next_tok(line, end_off, &pos);
	pp_tok = netdb_next_tok(line, end_off, &pos);
	if (!name || !pp_tok || !parse_port_proto(pp_tok, &port_net, &proto))
		return -1;

	nalias = ntok - 2;
	str_bytes = strlen(name) + 1 + strlen(proto) + 1;
	{
		size_t tpos = pos;
		for (i = 0; i < nalias; i++) {
			char *a = netdb_next_tok(line, end_off, &tpos);
			str_bytes += strlen(a) + 1;
		}
	}

	if (!netdb_buf_fits(buf, buflen, nalias + 1, str_bytes, &align))
		return ERANGE;

	se->s_aliases = (char **)(buf + align);
	dst = buf + align + (nalias + 1) * sizeof(char *);

	{
		size_t nl = strlen(name) + 1;
		se->s_name = dst;
		memcpy(dst, name, nl);
		dst += nl;
	}
	{
		size_t pl = strlen(proto) + 1;
		se->s_proto = dst;
		memcpy(dst, proto, pl);
		dst += pl;
	}
	for (i = 0; i < nalias; i++) {
		char *a = netdb_next_tok(line, end_off, &pos);
		size_t al = strlen(a) + 1;
		se->s_aliases[i] = dst;
		memcpy(dst, a, al);
		dst += al;
	}
	se->s_aliases[nalias] = 0;
	se->s_port = port_net;
	*res = se;
	return 0;
}

static void reset_servs_unlocked(int close_stream)
{
	if (close_stream && sf) {
		fclose(sf);
		sf = 0;
	} else if (sf) {
		rewind(sf);
	}
	free(p_line);
	p_line = 0;
	p_cap = 0;
	p_ntok = 0;
	p_end = 0;
	p_valid = 0;
}

void endservent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(servs_lock);
	reset_servs_unlocked(1);
	UNLOCK(servs_lock);
	pthread_setcancelstate(cs, 0);
}

void setservent(int stayopen)
{
	int cs;
	(void)stayopen;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(servs_lock);
	reset_servs_unlocked(0);
	if (!sf)
		sf = fopen("/etc/services", "rbe");
	UNLOCK(servs_lock);
	pthread_setcancelstate(cs, 0);
}

int getservent_r(struct servent *restrict result_buf, char *restrict buf,
	size_t buflen, struct servent **restrict result)
{
	int cs, rv;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(servs_lock);

	for (;;) {
		if (!p_valid) {
			if (!sf)
				sf = fopen("/etc/services", "rbe");
			if (!sf) {
				rv = ENOENT;
				goto out_err;
			}
			for (;;) {
				ssize_t l = getline(&p_line, &p_cap, sf);
				if (l < 0) {
					rv = ferror(sf) ? errno : ENOENT;
					if (!rv) rv = ENOENT;
					goto out_err;
				}
				p_ntok = netdb_split_line(p_line, &p_end);
				if (p_ntok >= 2) {
					size_t tpos = 0;
					char *n0 = netdb_next_tok(p_line, p_end, &tpos);
					char *n1 = netdb_next_tok(p_line, p_end, &tpos);
					int dp;
					const char *dpr;
					if (n0 && n1 && parse_port_proto(n1, &dp, &dpr)) {
						p_valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_serv_line(p_line, p_ntok, p_end, result_buf, buf, buflen, result);
		if (rv == ERANGE)
			goto out_err;
		p_valid = 0;
		if (rv == 0) {
			UNLOCK(servs_lock);
			pthread_setcancelstate(cs, 0);
			return 0;
		}
	}

out_err:
	UNLOCK(servs_lock);
	pthread_setcancelstate(cs, 0);
	errno = rv;
	return rv;
}

struct servent *getservent(void)
{
	struct servent *res = 0;
	if (!leg_buf) {
		leg_cap = 256;
		leg_buf = malloc(leg_cap);
		if (!leg_buf) { leg_cap = 0; return 0; }
	}
	for (;;) {
		int rv = getservent_r(&leg_se, leg_buf, leg_cap, &res);
		if (rv == 0) return res;
		if (rv != ERANGE) return 0;
		if (leg_cap > SIZE_MAX / 2) return 0;
		char *nb = realloc(leg_buf, leg_cap * 2);
		if (!nb) return 0;
		leg_buf = nb;
		leg_cap *= 2;
	}
}
