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

#define NETWORKS_PATH "/etc/networks"

static struct netdb_reader nr;

static struct netent leg_ne;
static char *leg_buf;
static size_t leg_cap;

static volatile int nets_lock[1];

/*
 * /etc/networks numbers are 1..4 dot-separated octets left-justified into a
 * 32-bit host-byte-order network number (e.g. "127" -> 0x7f000000).
 */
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
	size_t pos = 0, align;
	uint32_t net_val;

	if (ntok < 2)
		return -1;
	char *name = netdb_next_tok(line, end_off, &pos);
	char *addr_tok = netdb_next_tok(line, end_off, &pos);
	if (!name || !addr_tok || !parse_net_addr(addr_tok, &net_val))
		return -1;

	size_t nalias = ntok - 2;
	size_t nl = strlen(name) + 1;
	size_t str_bytes = nl + netdb_alias_bytes(line, end_off, pos, nalias);

	if (!netdb_buf_fits(buf, buflen, nalias + 1, str_bytes, &align))
		return ERANGE;

	ne->n_aliases = (char **)(buf + align);
	char *dst = (char *)(ne->n_aliases + nalias + 1);
	ne->n_name = dst;
	memcpy(dst, name, nl);
	dst += nl;
	netdb_copy_aliases(line, end_off, &pos, nalias, ne->n_aliases, dst);
	ne->n_addrtype = AF_INET;
	ne->n_net = net_val;
	*res = ne;
	return 0;
}

void setnetent(int stayopen)
{
	int cs;
	(void)stayopen;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(nets_lock);
	netdb_reader_reset(&nr, 0);
	if (!nr.fp)
		nr.fp = fopen(NETWORKS_PATH, "rbe");
	UNLOCK(nets_lock);
	pthread_setcancelstate(cs, 0);
}

void endnetent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(nets_lock);
	netdb_reader_reset(&nr, 1);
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
		if (!nr.valid) {
			if (!nr.fp)
				nr.fp = fopen(NETWORKS_PATH, "rbe");
			if (!nr.fp) {
				rv = ENOENT;
				goto out_eof;
			}
			for (;;) {
				if (getline(&nr.line, &nr.cap, nr.fp) < 0) {
					rv = ferror(nr.fp) ? errno : ENOENT;
					if (!rv)
						rv = ENOENT;
					goto out_eof;
				}
				nr.ntok = netdb_split_line(nr.line, &nr.end_off);
				if (nr.ntok >= 2) {
					size_t tpos = 0;
					char *n0 = netdb_next_tok(nr.line, nr.end_off, &tpos);
					char *n1 = netdb_next_tok(nr.line, nr.end_off, &tpos);
					uint32_t dummy;
					if (n0 && n1 && parse_net_addr(n1, &dummy)) {
						nr.valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_net_line(nr.line, nr.ntok, nr.end_off, result_buf, buf, buflen, result);
		if (rv == ERANGE) {
			UNLOCK(nets_lock);
			pthread_setcancelstate(cs, 0);
			errno = ERANGE;
			return ERANGE;
		}
		nr.valid = 0;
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

static int lookup_net(int by_name, const char *name, uint32_t net, int type,
	struct netent *restrict result_buf, char *restrict buf,
	size_t buflen, struct netent **restrict result, int *restrict h_errnop)
{
	int cs, rv = ENOENT;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;
	if ((by_name && !name) || (!by_name && type != AF_INET && type != 0)) {
		if (h_errnop)
			*h_errnop = HOST_NOT_FOUND;
		errno = ENOENT;
		return ENOENT;
	}

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	FILE *lf = fopen(NETWORKS_PATH, "rbe");
	if (lf) {
		char *line = 0;
		size_t cap = 0;
		while (getline(&line, &cap, lf) >= 0) {
			size_t end_off, pos = 0;
			size_t ntok = netdb_split_line(line, &end_off);
			if (ntok < 2)
				continue;
			char *n0 = netdb_next_tok(line, end_off, &pos);
			char *n1 = netdb_next_tok(line, end_off, &pos);
			uint32_t parsed_net;
			if (!n0 || !n1 || !parse_net_addr(n1, &parsed_net))
				continue;
			int matched = by_name
				? netdb_line_has_name(line, ntok, end_off, pos, n0, name)
				: (parsed_net == net);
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

int getnetbyname_r(const char *restrict name, struct netent *restrict result_buf,
	char *restrict buf, size_t buflen, struct netent **restrict result, int *restrict h_errnop)
{
	return lookup_net(1, name, 0, 0, result_buf, buf, buflen, result, h_errnop);
}

int getnetbyaddr_r(uint32_t net, int type, struct netent *restrict result_buf,
	char *restrict buf, size_t buflen, struct netent **restrict result, int *restrict h_errnop)
{
	return lookup_net(0, 0, net, type, result_buf, buf, buflen, result, h_errnop);
}

static struct netent *net_alloc_wrap(int mode, const char *name, uint32_t net, int type)
{
	struct netent *res = 0;
	int err = 0;
	if (netdb_ensure_buf(&leg_buf, &leg_cap, 0) < 0)
		return 0;
	for (;;) {
		int rv = mode == 0 ? getnetent_r(&leg_ne, leg_buf, leg_cap, &res, &err)
		       : mode == 1 ? getnetbyname_r(name, &leg_ne, leg_buf, leg_cap, &res, &err)
		                   : getnetbyaddr_r(net, type, &leg_ne, leg_buf, leg_cap, &res, &err);
		if (rv == 0)
			return res;
		if (rv != ERANGE || netdb_ensure_buf(&leg_buf, &leg_cap, 1) < 0)
			return 0;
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
