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

#define PROTOCOLS_PATH "/etc/protocols"

enum {
	PROTO_SRC_UNINIT  = 0,
	PROTO_SRC_FILE    = 1,
	PROTO_SRC_BUILTIN = 2
};

static struct netdb_reader pr;
static int pf_mode;
static size_t b_idx;

static struct protoent leg_pe;
static char *leg_buf;
static size_t leg_cap;

static volatile int protos_lock[1];

/* Compact built-in IANA fallback table when /etc/protocols is absent: <num><name>\0 */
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

static int pack_proto_line(char *line, size_t ntok, size_t end_off,
	struct protoent *pe, char *buf, size_t buflen, struct protoent **res)
{
	size_t pos = 0, align;
	int pno;

	if (ntok < 2)
		return -1;
	char *name = netdb_next_tok(line, end_off, &pos);
	char *num_tok = netdb_next_tok(line, end_off, &pos);
	if (!name || !num_tok || !netdb_parse_nonneg_int(num_tok, &pno))
		return -1;

	size_t nalias = ntok - 2;
	size_t nl = strlen(name) + 1;
	size_t str_bytes = nl + netdb_alias_bytes(line, end_off, pos, nalias);

	if (!netdb_buf_fits(buf, buflen, nalias + 1, str_bytes, &align))
		return ERANGE;

	pe->p_aliases = (char **)(buf + align);
	char *dst = (char *)(pe->p_aliases + nalias + 1);
	pe->p_name = dst;
	memcpy(dst, name, nl);
	dst += nl;
	netdb_copy_aliases(line, end_off, &pos, nalias, pe->p_aliases, dst);
	pe->p_proto = pno;
	*res = pe;
	return 0;
}

static int pack_builtin_proto(int pno, const char *name,
	struct protoent *pe, char *buf, size_t buflen, struct protoent **res)
{
	size_t align, nl = strlen(name) + 1;

	if (!netdb_buf_fits(buf, buflen, 1, nl, &align))
		return ERANGE;
	pe->p_aliases = (char **)(buf + align);
	pe->p_aliases[0] = 0;
	pe->p_name = (char *)(pe->p_aliases + 1);
	memcpy(pe->p_name, name, nl);
	pe->p_proto = pno;
	*res = pe;
	return 0;
}

static void reset_protos_unlocked(int close_stream)
{
	netdb_reader_reset(&pr, close_stream);
	pf_mode = (!close_stream && pr.fp) ? PROTO_SRC_FILE : PROTO_SRC_UNINIT;
	b_idx = 0;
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
	if (!pr.fp)
		pr.fp = fopen(PROTOCOLS_PATH, "rbe");
	pf_mode = pr.fp ? PROTO_SRC_FILE : PROTO_SRC_BUILTIN;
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

	if (pf_mode == PROTO_SRC_UNINIT) {
		pr.fp = fopen(PROTOCOLS_PATH, "rbe");
		pf_mode = pr.fp ? PROTO_SRC_FILE : PROTO_SRC_BUILTIN;
		b_idx = 0;
	}

	if (pf_mode == PROTO_SRC_BUILTIN) {
		if (b_idx >= sizeof protos) {
			rv = ENOENT;
			goto out_err;
		}
		int pno = protos[b_idx];
		const char *pname = (const char *)&protos[b_idx + 1];
		rv = pack_builtin_proto(pno, pname, result_buf, buf, buflen, result);
		if (rv == ERANGE)
			goto out_err;
		b_idx += strlen(pname) + 2;
		UNLOCK(protos_lock);
		pthread_setcancelstate(cs, 0);
		return 0;
	}

	for (;;) {
		if (!pr.valid) {
			for (;;) {
				if (getline(&pr.line, &pr.cap, pr.fp) < 0) {
					rv = ferror(pr.fp) ? errno : ENOENT;
					if (!rv)
						rv = ENOENT;
					goto out_err;
				}
				pr.ntok = netdb_split_line(pr.line, &pr.end_off);
				if (pr.ntok >= 2) {
					size_t tpos = 0;
					char *n0 = netdb_next_tok(pr.line, pr.end_off, &tpos);
					char *n1 = netdb_next_tok(pr.line, pr.end_off, &tpos);
					int dummy;
					if (n0 && n1 && netdb_parse_nonneg_int(n1, &dummy)) {
						pr.valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_proto_line(pr.line, pr.ntok, pr.end_off, result_buf, buf, buflen, result);
		if (rv == ERANGE)
			goto out_err;
		pr.valid = 0;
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

static int lookup_proto(int by_name, const char *name, int proto,
	struct protoent *restrict result_buf, char *restrict buf,
	size_t buflen, struct protoent **restrict result)
{
	int cs, rv = 0;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;
	if (by_name && !name)
		return 0;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	FILE *lf = fopen(PROTOCOLS_PATH, "rbe");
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
			int pno;
			if (!n0 || !n1 || !netdb_parse_nonneg_int(n1, &pno))
				continue;
			int matched = by_name
				? netdb_line_has_name(line, ntok, end_off, pos, n0, name)
				: (pno == proto);
			if (matched) {
				rv = pack_proto_line(line, ntok, end_off, result_buf, buf, buflen, result);
				break;
			}
		}
		free(line);
		fclose(lf);
	} else {
		for (size_t i = 0; i < sizeof protos; ) {
			int pno = protos[i];
			const char *pname = (const char *)&protos[i + 1];
			if (by_name ? !strcmp(pname, name) : (pno == proto)) {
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

int getprotobyname_r(const char *restrict name, struct protoent *restrict result_buf,
	char *restrict buf, size_t buflen, struct protoent **restrict result)
{
	return lookup_proto(1, name, 0, result_buf, buf, buflen, result);
}

int getprotobynumber_r(int proto, struct protoent *restrict result_buf,
	char *restrict buf, size_t buflen, struct protoent **restrict result)
{
	return lookup_proto(0, 0, proto, result_buf, buf, buflen, result);
}

static struct protoent *proto_alloc_wrap(int mode, const char *name, int num)
{
	struct protoent *res = 0;
	if (netdb_ensure_buf(&leg_buf, &leg_cap, 0) < 0)
		return 0;
	for (;;) {
		int rv = mode == 0 ? getprotoent_r(&leg_pe, leg_buf, leg_cap, &res)
		       : mode == 1 ? getprotobyname_r(name, &leg_pe, leg_buf, leg_cap, &res)
		                   : getprotobynumber_r(num, &leg_pe, leg_buf, leg_cap, &res);
		if (rv == 0)
			return res;
		if (rv != ERANGE || netdb_ensure_buf(&leg_buf, &leg_cap, 1) < 0)
			return 0;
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
