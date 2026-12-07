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

#define SERVICES_PATH "/etc/services"

static struct netdb_reader sr;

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
	size_t pos = 0, align;
	const char *proto;
	int port_net;

	if (ntok < 2)
		return -1;
	char *name = netdb_next_tok(line, end_off, &pos);
	char *pp_tok = netdb_next_tok(line, end_off, &pos);
	if (!name || !pp_tok || !parse_port_proto(pp_tok, &port_net, &proto))
		return -1;

	size_t nalias = ntok - 2;
	size_t nl = strlen(name) + 1;
	size_t pl = strlen(proto) + 1;
	size_t str_bytes = nl + pl + netdb_alias_bytes(line, end_off, pos, nalias);

	if (!netdb_buf_fits(buf, buflen, nalias + 1, str_bytes, &align))
		return ERANGE;

	se->s_aliases = (char **)(buf + align);
	char *dst = (char *)(se->s_aliases + nalias + 1);
	se->s_name = dst;
	memcpy(dst, name, nl);
	dst += nl;
	se->s_proto = dst;
	memcpy(dst, proto, pl);
	dst += pl;

	netdb_copy_aliases(line, end_off, &pos, nalias, se->s_aliases, dst);
	se->s_port = port_net;
	*res = se;
	return 0;
}

void endservent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(servs_lock);
	netdb_reader_reset(&sr, 1);
	UNLOCK(servs_lock);
	pthread_setcancelstate(cs, 0);
}

void setservent(int stayopen)
{
	int cs;
	(void)stayopen;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(servs_lock);
	netdb_reader_reset(&sr, 0);
	if (!sr.fp)
		sr.fp = fopen(SERVICES_PATH, "rbe");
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
		if (!sr.valid) {
			if (!sr.fp)
				sr.fp = fopen(SERVICES_PATH, "rbe");
			if (!sr.fp) {
				rv = ENOENT;
				goto out_err;
			}
			for (;;) {
				if (getline(&sr.line, &sr.cap, sr.fp) < 0) {
					rv = ferror(sr.fp) ? errno : ENOENT;
					if (!rv)
						rv = ENOENT;
					goto out_err;
				}
				sr.ntok = netdb_split_line(sr.line, &sr.end_off);
				if (sr.ntok >= 2) {
					size_t tpos = 0;
					char *n0 = netdb_next_tok(sr.line, sr.end_off, &tpos);
					char *n1 = netdb_next_tok(sr.line, sr.end_off, &tpos);
					int dp;
					const char *dpr;
					if (n0 && n1 && parse_port_proto(n1, &dp, &dpr)) {
						sr.valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_serv_line(sr.line, sr.ntok, sr.end_off, result_buf, buf, buflen, result);
		if (rv == ERANGE)
			goto out_err;
		sr.valid = 0;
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
	if (netdb_ensure_buf(&leg_buf, &leg_cap, 0) < 0)
		return 0;
	for (;;) {
		int rv = getservent_r(&leg_se, leg_buf, leg_cap, &res);
		if (rv == 0)
			return res;
		if (rv != ERANGE || netdb_ensure_buf(&leg_buf, &leg_cap, 1) < 0)
			return 0;
	}
}
