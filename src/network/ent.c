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

static FILE *hf;
static char *p_line;
static size_t p_cap;
static size_t p_ntok;
static size_t p_end;
static int p_valid;

static struct hostent leg_he;
static char *leg_buf;
static size_t leg_cap;

static volatile int hosts_lock[1];

static int pack_host_line(char *line, size_t ntok, size_t end_off,
	struct hostent *he, char *buf, size_t buflen, struct hostent **res)
{
	size_t pos = 0, align, i, str_bytes = 0, nalias;
	char *ip_tok, *canon, *dst;
	unsigned char addr[16];
	int af, alen;

	if (ntok < 2)
		return -1;
	ip_tok = netdb_next_tok(line, end_off, &pos);
	canon = netdb_next_tok(line, end_off, &pos);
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

	nalias = ntok - 2;
	str_bytes = strlen(canon) + 1;
	{
		size_t tpos = pos;
		for (i = 0; i < nalias; i++) {
			char *a = netdb_next_tok(line, end_off, &tpos);
			str_bytes += strlen(a) + 1;
		}
	}

	if (!netdb_buf_fits(buf, buflen, (nalias + 1) + 2, (size_t)alen + str_bytes, &align))
		return ERANGE;

	he->h_aliases = (char **)(buf + align);
	he->h_addr_list = he->h_aliases + (nalias + 1);
	dst = (char *)(he->h_addr_list + 2);

	memcpy(dst, addr, (size_t)alen);
	he->h_addr_list[0] = dst;
	he->h_addr_list[1] = 0;
	dst += alen;

	he->h_addrtype = af;
	he->h_length = alen;

	{
		size_t clen = strlen(canon) + 1;
		he->h_name = dst;
		memcpy(dst, canon, clen);
		dst += clen;
	}
	for (i = 0; i < nalias; i++) {
		char *a = netdb_next_tok(line, end_off, &pos);
		size_t al = strlen(a) + 1;
		he->h_aliases[i] = dst;
		memcpy(dst, a, al);
		dst += al;
	}
	he->h_aliases[nalias] = 0;
	*res = he;
	return 0;
}

static void reset_hosts_unlocked(int close_stream)
{
	if (close_stream && hf) {
		fclose(hf);
		hf = 0;
	} else if (hf) {
		rewind(hf);
	}
	free(p_line);
	p_line = 0;
	p_cap = 0;
	p_ntok = 0;
	p_end = 0;
	p_valid = 0;
}

void sethostent(int stayopen)
{
	int cs;
	(void)stayopen;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(hosts_lock);
	reset_hosts_unlocked(0);
	if (!hf)
		hf = fopen("/etc/hosts", "rbe");
	UNLOCK(hosts_lock);
	pthread_setcancelstate(cs, 0);
}

void endhostent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(hosts_lock);
	reset_hosts_unlocked(1);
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
		if (!p_valid) {
			if (!hf)
				hf = fopen("/etc/hosts", "rbe");
			if (!hf) {
				rv = ENOENT;
				goto out_eof;
			}
			for (;;) {
				ssize_t l = getline(&p_line, &p_cap, hf);
				if (l < 0) {
					rv = ferror(hf) ? errno : ENOENT;
					if (!rv) rv = ENOENT;
					goto out_eof;
				}
				p_ntok = netdb_split_line(p_line, &p_end);
				if (p_ntok >= 2) {
					char *ip_tok;
					size_t tpos = 0;
					unsigned char tmp[16];
					ip_tok = netdb_next_tok(p_line, p_end, &tpos);
					if (ip_tok && (inet_pton(AF_INET, ip_tok, tmp) == 1 ||
					    inet_pton(AF_INET6, ip_tok, tmp) == 1)) {
						p_valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_host_line(p_line, p_ntok, p_end, result_buf, buf, buflen, result);
		if (rv == ERANGE) {
			UNLOCK(hosts_lock);
			pthread_setcancelstate(cs, 0);
			errno = ERANGE;
			return ERANGE;
		}
		p_valid = 0;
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
	if (!leg_buf) {
		leg_cap = 256;
		leg_buf = malloc(leg_cap);
		if (!leg_buf) { leg_cap = 0; return 0; }
	}
	for (;;) {
		int rv = gethostent_r(&leg_he, leg_buf, leg_cap, &res, &err);
		if (rv == 0) return res;
		if (rv != ERANGE) return 0;
		if (leg_cap > SIZE_MAX / 2) return 0;
		char *nb = realloc(leg_buf, leg_cap * 2);
		if (!nb) return 0;
		leg_buf = nb;
		leg_cap *= 2;
	}
}
