#define _GNU_SOURCE
#include <arpa/inet.h>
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

#define HOSTS_PATH "/etc/hosts"

static struct netdb_reader hr;

static struct hostent leg_he;
static char *leg_buf;
static size_t leg_cap;

static volatile int hosts_lock[1];

static int pack_host_line(char *line, size_t ntok, size_t end_off,
	struct hostent *he, char *buf, size_t buflen, struct hostent **res)
{
	size_t pos = 0, align;
	unsigned char addr[16];
	int af, alen;

	if (ntok < 2)
		return -1;
	char *ip_tok = netdb_next_tok(line, end_off, &pos);
	char *canon = netdb_next_tok(line, end_off, &pos);
	if (!ip_tok || !canon)
		return -1;

	if (inet_pton(AF_INET, ip_tok, addr) == 1) {
		af = AF_INET;
		alen = 4;
	} else if (inet_pton(AF_INET6, ip_tok, addr) == 1) {
		af = AF_INET6;
		alen = 16;
	} else {
		return -1;
	}

	size_t nalias = ntok - 2;
	size_t clen = strlen(canon) + 1;
	size_t str_bytes = clen + netdb_alias_bytes(line, end_off, pos, nalias);

	if (!netdb_buf_fits(buf, buflen, (nalias + 1) + 2, (size_t)alen + str_bytes, &align))
		return ERANGE;

	he->h_aliases = (char **)(buf + align);
	he->h_addr_list = he->h_aliases + (nalias + 1);
	char *dst = (char *)(he->h_addr_list + 2);

	memcpy(dst, addr, (size_t)alen);
	he->h_addr_list[0] = dst;
	he->h_addr_list[1] = 0;
	dst += alen;

	he->h_addrtype = af;
	he->h_length = alen;
	he->h_name = dst;
	memcpy(dst, canon, clen);
	dst += clen;

	netdb_copy_aliases(line, end_off, &pos, nalias, he->h_aliases, dst);
	*res = he;
	return 0;
}

void sethostent(int stayopen)
{
	int cs;
	(void)stayopen;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(hosts_lock);
	netdb_reader_reset(&hr, 0);
	if (!hr.fp)
		hr.fp = fopen(HOSTS_PATH, "rbe");
	UNLOCK(hosts_lock);
	pthread_setcancelstate(cs, 0);
}

void endhostent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(hosts_lock);
	netdb_reader_reset(&hr, 1);
	UNLOCK(hosts_lock);
	pthread_setcancelstate(cs, 0);
}

int gethostent_r(struct hostent *restrict result_buf, char *restrict buf,
	size_t buflen, struct hostent **restrict result, int *restrict h_errnop)
{
	int cs, rv;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(hosts_lock);

	for (;;) {
		if (!hr.valid) {
			if (!hr.fp)
				hr.fp = fopen(HOSTS_PATH, "rbe");
			if (!hr.fp) {
				rv = ENOENT;
				goto out_eof;
			}
			for (;;) {
				if (getline(&hr.line, &hr.cap, hr.fp) < 0) {
					rv = ferror(hr.fp) ? errno : ENOENT;
					if (!rv)
						rv = ENOENT;
					goto out_eof;
				}
				hr.ntok = netdb_split_line(hr.line, &hr.end_off);
				if (hr.ntok >= 2) {
					size_t tpos = 0;
					unsigned char tmp[16];
					char *ip_tok = netdb_next_tok(hr.line, hr.end_off, &tpos);
					if (ip_tok && (inet_pton(AF_INET, ip_tok, tmp) == 1 ||
					    inet_pton(AF_INET6, ip_tok, tmp) == 1)) {
						hr.valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_host_line(hr.line, hr.ntok, hr.end_off, result_buf, buf, buflen, result);
		if (rv == ERANGE) {
			UNLOCK(hosts_lock);
			pthread_setcancelstate(cs, 0);
			errno = ERANGE;
			return ERANGE;
		}
		hr.valid = 0;
		if (rv == 0) {
			UNLOCK(hosts_lock);
			pthread_setcancelstate(cs, 0);
			return 0;
		}
	}

out_eof:
	UNLOCK(hosts_lock);
	pthread_setcancelstate(cs, 0);
	if (h_errnop)
		*h_errnop = HOST_NOT_FOUND;
	errno = rv;
	return rv;
}

struct hostent *gethostent(void)
{
	struct hostent *res = 0;
	int err = 0;
	if (netdb_ensure_buf(&leg_buf, &leg_cap, 0) < 0)
		return 0;
	for (;;) {
		int rv = gethostent_r(&leg_he, leg_buf, leg_cap, &res, &err);
		if (rv == 0)
			return res;
		if (rv != ERANGE || netdb_ensure_buf(&leg_buf, &leg_cap, 1) < 0)
			return 0;
	}
}
