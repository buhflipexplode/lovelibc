#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <netdb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lock.h"
#include "netdb_ent.h"

static FILE *pf;
static int pf_mode; /* 0 = uninit, 1 = file, 2 = builtin fallback */
static size_t b_idx;
static char *p_line;
static size_t p_cap;
static size_t p_ntok;
static size_t p_end;
static int p_valid;

static struct protoent leg_pe;
static char *leg_buf;
static size_t leg_cap;

static volatile int protos_lock[1];

static const unsigned char protos[] = {
	"\000ip\0"
	"\001icmp\0"
	"\002igmp\0"
	"\003ggp\0"
	"\004ipencap\0"
	"\005st\0"
	"\006tcp\0"
	"\010egp\0"
	"\014pup\0"
	"\021udp\0"
	"\024hmp\0"
	"\026xns-idp\0"
	"\033rdp\0"
	"\035iso-tp4\0"
	"\044xtp\0"
	"\045ddp\0"
	"\046idpr-cmtp\0"
	"\051ipv6\0"
	"\053ipv6-route\0"
	"\054ipv6-frag\0"
	"\055idrp\0"
	"\056rsvp\0"
	"\057gre\0"
	"\062esp\0"
	"\063ah\0"
	"\071skip\0"
	"\072ipv6-icmp\0"
	"\073ipv6-nonxt\0"
	"\074ipv6-opts\0"
	"\111rspf\0"
	"\121vmtp\0"
	"\131ospf\0"
	"\136ipip\0"
	"\142encap\0"
	"\147pim\0"
	"\377raw"
};

static int parse_proto_num(const char *s, int *out)
{
	char *end;
	long v;
	if (!s || *s < '0' || *s > '9')
		return 0;
	errno = 0;
	v = strtol(s, &end, 10);
	if (errno || end == s || *end != 0 || v < 0 || v > INT_MAX)
		return 0;
	*out = (int)v;
	return 1;
}

static int pack_proto_line(char *line, size_t ntok, size_t end_off,
	struct protoent *pe, char *buf, size_t buflen, struct protoent **res)
{
	size_t pos = 0, align, i, nalias, str_bytes;
	char *name, *num_tok, *dst;
	int pno;

	if (ntok < 2)
		return -1;
	name = netdb_next_tok(line, end_off, &pos);
	num_tok = netdb_next_tok(line, end_off, &pos);
	if (!name || !num_tok || !parse_proto_num(num_tok, &pno))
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

	pe->p_aliases = (char **)(buf + align);
	dst = buf + align + (nalias + 1) * sizeof(char *);

	{
		size_t nl = strlen(name) + 1;
		pe->p_name = dst;
		memcpy(dst, name, nl);
		dst += nl;
	}
	for (i = 0; i < nalias; i++) {
		char *a = netdb_next_tok(line, end_off, &pos);
		size_t al = strlen(a) + 1;
		pe->p_aliases[i] = dst;
		memcpy(dst, a, al);
		dst += al;
	}
	pe->p_aliases[nalias] = 0;
	pe->p_proto = pno;
	*res = pe;
	return 0;
}

static int pack_builtin_proto(int pno, const char *name,
	struct protoent *pe, char *buf, size_t buflen, struct protoent **res)
{
	size_t align, nl = strlen(name) + 1;
	char *dst;

	if (!netdb_buf_fits(buf, buflen, 1, nl, &align))
		return ERANGE;
	pe->p_aliases = (char **)(buf + align);
	pe->p_aliases[0] = 0;
	dst = buf + align + sizeof(char *);
	pe->p_name = dst;
	memcpy(dst, name, nl);
	pe->p_proto = pno;
	*res = pe;
	return 0;
}

static void reset_protos_unlocked(int close_stream)
{
	if (close_stream) {
		if (pf) fclose(pf);
		pf = 0;
		pf_mode = 0;
	} else if (pf) {
		rewind(pf);
		pf_mode = 1;
	} else {
		pf_mode = 0;
	}
	b_idx = 0;
	free(p_line);
	p_line = 0;
	p_cap = 0;
	p_ntok = 0;
	p_end = 0;
	p_valid = 0;
}

void endprotoent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(protos_lock);
	reset_protos_unlocked(1);
	UNLOCK(protos_lock);
	pthread_setcancelstate(cs, 0);
}

void setprotoent(int stayopen)
{
	int cs;
	(void)stayopen;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(protos_lock);
	reset_protos_unlocked(0);
	pf = pf ? pf : fopen("/etc/protocols", "rbe");
	pf_mode = pf ? 1 : 2;
	UNLOCK(protos_lock);
	pthread_setcancelstate(cs, 0);
}

int getprotoent_r(struct protoent *restrict result_buf, char *restrict buf,
	size_t buflen, struct protoent **restrict result)
{
	int cs, rv;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(protos_lock);

	if (pf_mode == 0) {
		pf = fopen("/etc/protocols", "rbe");
		pf_mode = pf ? 1 : 2;
		b_idx = 0;
	}

	if (pf_mode == 2) {
		if (b_idx >= sizeof protos) {
			rv = ENOENT;
			goto out_err;
		}
		{
			int pno = protos[b_idx];
			const char *pname = (const char *)&protos[b_idx + 1];
			rv = pack_builtin_proto(pno, pname, result_buf, buf, buflen, result);
			if (rv == ERANGE)
				goto out_err;
			b_idx += strlen(pname) + 2;
		}
		UNLOCK(protos_lock);
		pthread_setcancelstate(cs, 0);
		return 0;
	}

	for (;;) {
		if (!p_valid) {
			for (;;) {
				ssize_t l = getline(&p_line, &p_cap, pf);
				if (l < 0) {
					rv = ferror(pf) ? errno : ENOENT;
					if (!rv) rv = ENOENT;
					goto out_err;
				}
				p_ntok = netdb_split_line(p_line, &p_end);
				if (p_ntok >= 2) {
					size_t tpos = 0;
					char *n0 = netdb_next_tok(p_line, p_end, &tpos);
					char *n1 = netdb_next_tok(p_line, p_end, &tpos);
					int dummy;
					if (n0 && n1 && parse_proto_num(n1, &dummy)) {
						p_valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_proto_line(p_line, p_ntok, p_end, result_buf, buf, buflen, result);
		if (rv == ERANGE)
			goto out_err;
		p_valid = 0;
		if (rv == 0) {
			UNLOCK(protos_lock);
			pthread_setcancelstate(cs, 0);
			return 0;
		}
	}

out_err:
	UNLOCK(protos_lock);
	pthread_setcancelstate(cs, 0);
	errno = rv;
	return rv;
}

int getprotobyname_r(const char *restrict name, struct protoent *restrict result_buf,
	char *restrict buf, size_t buflen, struct protoent **restrict result)
{
	FILE *lf;
	int cs, rv = 0;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;
	if (!name)
		return 0;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	lf = fopen("/etc/protocols", "rbe");
	if (lf) {
		char *line = 0;
		size_t cap = 0;
		ssize_t l;
		while ((l = getline(&line, &cap, lf)) >= 0) {
			size_t end_off, ntok, pos = 0, i;
			char *n0, *n1;
			int pno, matched = 0;
			ntok = netdb_split_line(line, &end_off);
			if (ntok < 2) continue;
			n0 = netdb_next_tok(line, end_off, &pos);
			n1 = netdb_next_tok(line, end_off, &pos);
			if (!n0 || !n1 || !parse_proto_num(n1, &pno)) continue;
			if (!strcmp(n0, name)) matched = 1;
			for (i = 2; !matched && i < ntok; i++) {
				char *a = netdb_next_tok(line, end_off, &pos);
				if (a && !strcmp(a, name)) matched = 1;
			}
			if (matched) {
				rv = pack_proto_line(line, ntok, end_off, result_buf, buf, buflen, result);
				break;
			}
		}
		free(line);
		fclose(lf);
	} else {
		size_t i = 0;
		while (i < sizeof protos) {
			int pno = protos[i];
			const char *pname = (const char *)&protos[i + 1];
			if (!strcmp(pname, name)) {
				rv = pack_builtin_proto(pno, pname, result_buf, buf, buflen, result);
				break;
			}
			i += strlen(pname) + 2;
		}
	}
	pthread_setcancelstate(cs, 0);

	if (rv == ERANGE)
		errno = ERANGE;
	return rv;
}

int getprotobynumber_r(int proto, struct protoent *restrict result_buf,
	char *restrict buf, size_t buflen, struct protoent **restrict result)
{
	FILE *lf;
	int cs, rv = 0;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	lf = fopen("/etc/protocols", "rbe");
	if (lf) {
		char *line = 0;
		size_t cap = 0;
		ssize_t l;
		while ((l = getline(&line, &cap, lf)) >= 0) {
			size_t end_off, ntok, pos = 0;
			char *n0, *n1;
			int pno;
			ntok = netdb_split_line(line, &end_off);
			if (ntok < 2) continue;
			n0 = netdb_next_tok(line, end_off, &pos);
			n1 = netdb_next_tok(line, end_off, &pos);
			if (!n0 || !n1 || !parse_proto_num(n1, &pno)) continue;
			if (pno == proto) {
				rv = pack_proto_line(line, ntok, end_off, result_buf, buf, buflen, result);
				break;
			}
		}
		free(line);
		fclose(lf);
	} else {
		size_t i = 0;
		while (i < sizeof protos) {
			int pno = protos[i];
			const char *pname = (const char *)&protos[i + 1];
			if (pno == proto) {
				rv = pack_builtin_proto(pno, pname, result_buf, buf, buflen, result);
				break;
			}
			i += strlen(pname) + 2;
		}
	}
	pthread_setcancelstate(cs, 0);

	if (rv == ERANGE)
		errno = ERANGE;
	return rv;
}

static struct protoent *proto_alloc_wrap(int mode, const char *name, int num)
{
	struct protoent *res = 0;
	if (!leg_buf) {
		leg_cap = 256;
		leg_buf = malloc(leg_cap);
		if (!leg_buf) { leg_cap = 0; return 0; }
	}
	for (;;) {
		int rv = mode == 0 ? getprotoent_r(&leg_pe, leg_buf, leg_cap, &res)
		       : mode == 1 ? getprotobyname_r(name, &leg_pe, leg_buf, leg_cap, &res)
		                   : getprotobynumber_r(num, &leg_pe, leg_buf, leg_cap, &res);
		if (rv == 0) return res;
		if (rv != ERANGE) return 0;
		if (leg_cap > SIZE_MAX / 2) return 0;
		char *nb = realloc(leg_buf, leg_cap * 2);
		if (!nb) return 0;
		leg_buf = nb;
		leg_cap *= 2;
	}
}

struct protoent *getprotoent(void)
{
	return proto_alloc_wrap(0, 0, 0);
}

struct protoent *getprotobyname(const char *name)
{
	return proto_alloc_wrap(1, name, 0);
}

struct protoent *getprotobynumber(int num)
{
	return proto_alloc_wrap(2, 0, num);
}
