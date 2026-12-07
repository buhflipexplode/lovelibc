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

#define RPC_DB_PATH "/etc/rpc"

static struct netdb_reader rr;

static struct rpcent leg_re;
static char *leg_buf;
static size_t leg_cap;

static volatile int rpc_lock[1];
static volatile int rpc_leg_lock[1];

static int pack_rpc_line(char *line, size_t ntok, size_t end_off,
	struct rpcent *re, char *buf, size_t buflen, struct rpcent **res)
{
	size_t pos = 0, align;
	int rno;

	if (ntok < 2)
		return -1;
	char *name = netdb_next_tok(line, end_off, &pos);
	char *num_tok = netdb_next_tok(line, end_off, &pos);
	if (!name || !num_tok || !netdb_parse_nonneg_int(num_tok, &rno))
		return -1;

	size_t nalias = ntok - 2;
	size_t nl = strlen(name) + 1;
	size_t str_bytes = nl + netdb_alias_bytes(line, end_off, pos, nalias);

	if (!netdb_buf_fits(buf, buflen, nalias + 1, str_bytes, &align))
		return ERANGE;

	re->r_aliases = (char **)(buf + align);
	char *dst = (char *)(re->r_aliases + nalias + 1);
	re->r_name = dst;
	memcpy(dst, name, nl);
	dst += nl;
	netdb_copy_aliases(line, end_off, &pos, nalias, re->r_aliases, dst);
	re->r_number = rno;
	*res = re;
	return 0;
}

void endrpcent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(rpc_lock);
	netdb_reader_reset(&rr, 1);
	UNLOCK(rpc_lock);
	pthread_setcancelstate(cs, 0);
}

void setrpcent(int stayopen)
{
	int cs;
	(void)stayopen;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(rpc_lock);
	netdb_reader_reset(&rr, 0);
	if (!rr.fp)
		rr.fp = fopen(RPC_DB_PATH, "rbe");
	UNLOCK(rpc_lock);
	pthread_setcancelstate(cs, 0);
}

int getrpcent_r(struct rpcent *restrict result_buf, char *restrict buf,
	size_t buflen, struct rpcent **restrict result)
{
	int cs, rv;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(rpc_lock);

	if (!rr.fp) {
		rr.fp = fopen(RPC_DB_PATH, "rbe");
		if (!rr.fp) {
			rv = ENOENT;
			goto out_err;
		}
	}

	for (;;) {
		if (!rr.valid) {
			for (;;) {
				if (getline(&rr.line, &rr.cap, rr.fp) < 0) {
					rv = ferror(rr.fp) ? errno : ENOENT;
					if (!rv)
						rv = ENOENT;
					goto out_err;
				}
				rr.ntok = netdb_split_line(rr.line, &rr.end_off);
				if (rr.ntok >= 2) {
					size_t tpos = 0;
					char *n0 = netdb_next_tok(rr.line, rr.end_off, &tpos);
					char *n1 = netdb_next_tok(rr.line, rr.end_off, &tpos);
					int dummy;
					if (n0 && n1 && netdb_parse_nonneg_int(n1, &dummy)) {
						rr.valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_rpc_line(rr.line, rr.ntok, rr.end_off, result_buf, buf, buflen, result);
		if (rv == ERANGE)
			goto out_err;
		rr.valid = 0;
		if (rv == 0) {
			UNLOCK(rpc_lock);
			pthread_setcancelstate(cs, 0);
			return 0;
		}
	}

out_err:
	UNLOCK(rpc_lock);
	pthread_setcancelstate(cs, 0);
	errno = rv;
	return rv;
}

static int lookup_rpc_file(int by_name, const char *name, int number,
	struct rpcent *restrict result_buf, char *restrict buf,
	size_t buflen, struct rpcent **restrict result)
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
	FILE *lf = fopen(RPC_DB_PATH, "rbe");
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
			int rno;
			if (!n0 || !n1 || !netdb_parse_nonneg_int(n1, &rno))
				continue;
			int matched = by_name
				? netdb_line_has_name(line, ntok, end_off, pos, n0, name)
				: (rno == number);
			if (matched) {
				rv = pack_rpc_line(line, ntok, end_off, result_buf, buf, buflen, result);
				break;
			}
		}
		free(line);
		fclose(lf);
	}
	pthread_setcancelstate(cs, 0);

	if (rv == ERANGE)
		errno = ERANGE;
	return rv;
}

int getrpcbyname_r(const char *restrict name, struct rpcent *restrict result_buf,
	char *restrict buf, size_t buflen, struct rpcent **restrict result)
{
	return lookup_rpc_file(1, name, 0, result_buf, buf, buflen, result);
}

int getrpcbynumber_r(int number, struct rpcent *restrict result_buf,
	char *restrict buf, size_t buflen, struct rpcent **restrict result)
{
	return lookup_rpc_file(0, 0, number, result_buf, buf, buflen, result);
}

static struct rpcent *rpc_alloc_wrap(int mode, const char *name, int num)
{
	struct rpcent *res = 0;
	int cs;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(rpc_leg_lock);
	if (netdb_ensure_buf(&leg_buf, &leg_cap, 0) == 0) {
		for (;;) {
			int rv = mode == 0 ? getrpcent_r(&leg_re, leg_buf, leg_cap, &res)
			       : mode == 1 ? getrpcbyname_r(name, &leg_re, leg_buf, leg_cap, &res)
			                   : getrpcbynumber_r(num, &leg_re, leg_buf, leg_cap, &res);
			if (rv == 0)
				break;
			if (rv != ERANGE || netdb_ensure_buf(&leg_buf, &leg_cap, 1) < 0) {
				res = 0;
				break;
			}
		}
	}
	UNLOCK(rpc_leg_lock);
	pthread_setcancelstate(cs, 0);
	return res;
}

struct rpcent *getrpcent(void)
{
	return rpc_alloc_wrap(0, 0, 0);
}

struct rpcent *getrpcbyname(const char *name)
{
	return rpc_alloc_wrap(1, name, 0);
}

struct rpcent *getrpcbynumber(int num)
{
	return rpc_alloc_wrap(2, 0, num);
}
