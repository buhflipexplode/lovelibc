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

static FILE *rf;
static char *r_line;
static size_t r_cap;
static size_t r_ntok;
static size_t r_end;
static int r_valid;

static struct rpcent leg_re;
static char *leg_buf;
static size_t leg_cap;

static volatile int rpc_lock[1];
static volatile int rpc_leg_lock[1];

static int parse_rpc_num(const char *s, int *out)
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

static int pack_rpc_line(char *line, size_t ntok, size_t end_off,
	struct rpcent *re, char *buf, size_t buflen, struct rpcent **res)
{
	size_t pos = 0, align, i, nalias, str_bytes;
	char *name, *num_tok, *dst;
	int rno;

	if (ntok < 2)
		return -1;
	name = netdb_next_tok(line, end_off, &pos);
	num_tok = netdb_next_tok(line, end_off, &pos);
	if (!name || !num_tok || !parse_rpc_num(num_tok, &rno))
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

	re->r_aliases = (char **)(buf + align);
	dst = buf + align + (nalias + 1) * sizeof(char *);

	{
		size_t nl = strlen(name) + 1;
		re->r_name = dst;
		memcpy(dst, name, nl);
		dst += nl;
	}
	for (i = 0; i < nalias; i++) {
		char *a = netdb_next_tok(line, end_off, &pos);
		size_t al = strlen(a) + 1;
		re->r_aliases[i] = dst;
		memcpy(dst, a, al);
		dst += al;
	}
	re->r_aliases[nalias] = 0;
	re->r_number = rno;
	*res = re;
	return 0;
}

static void reset_rpc_unlocked(int close_stream)
{
	if (close_stream) {
		if (rf) fclose(rf);
		rf = 0;
	} else if (rf) {
		rewind(rf);
	}
	free(r_line);
	r_line = 0;
	r_cap = 0;
	r_ntok = 0;
	r_end = 0;
	r_valid = 0;
}

void endrpcent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(rpc_lock);
	reset_rpc_unlocked(1);
	UNLOCK(rpc_lock);
	pthread_setcancelstate(cs, 0);
}

void setrpcent(int stayopen)
{
	int cs;
	(void)stayopen;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(rpc_lock);
	reset_rpc_unlocked(0);
	if (!rf)
		rf = fopen(RPC_DB_PATH, "rbe");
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

	if (!rf) {
		rf = fopen(RPC_DB_PATH, "rbe");
		if (!rf) {
			rv = ENOENT;
			goto out_err;
		}
	}

	for (;;) {
		if (!r_valid) {
			for (;;) {
				ssize_t l = getline(&r_line, &r_cap, rf);
				if (l < 0) {
					rv = ferror(rf) ? errno : ENOENT;
					if (!rv) rv = ENOENT;
					goto out_err;
				}
				r_ntok = netdb_split_line(r_line, &r_end);
				if (r_ntok >= 2) {
					size_t tpos = 0;
					char *n0 = netdb_next_tok(r_line, r_end, &tpos);
					char *n1 = netdb_next_tok(r_line, r_end, &tpos);
					int dummy;
					if (n0 && n1 && parse_rpc_num(n1, &dummy)) {
						r_valid = 1;
						break;
					}
				}
			}
		}

		rv = pack_rpc_line(r_line, r_ntok, r_end, result_buf, buf, buflen, result);
		if (rv == ERANGE)
			goto out_err;
		r_valid = 0;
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
	FILE *lf;
	int cs, rv = 0;

	if (!result)
		return EINVAL;
	*result = 0;
	if (!result_buf || (!buf && buflen))
		return EINVAL;
	if (by_name && !name)
		return 0;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	lf = fopen(RPC_DB_PATH, "rbe");
	if (lf) {
		char *line = 0;
		size_t cap = 0;
		while (getline(&line, &cap, lf) >= 0) {
			size_t end_off, ntok, pos = 0, i;
			char *n0, *n1;
			int rno, matched = 0;

			ntok = netdb_split_line(line, &end_off);
			if (ntok < 2)
				continue;
			n0 = netdb_next_tok(line, end_off, &pos);
			n1 = netdb_next_tok(line, end_off, &pos);
			if (!n0 || !n1 || !parse_rpc_num(n1, &rno))
				continue;
			if (by_name) {
				if (!strcmp(n0, name))
					matched = 1;
				for (i = 2; !matched && i < ntok; i++) {
					char *a = netdb_next_tok(line, end_off, &pos);
					if (a && !strcmp(a, name))
						matched = 1;
				}
			} else if (rno == number) {
				matched = 1;
			}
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
	if (!leg_buf) {
		leg_cap = 256;
		leg_buf = malloc(leg_cap);
		if (!leg_buf) {
			leg_cap = 0;
			UNLOCK(rpc_leg_lock);
			pthread_setcancelstate(cs, 0);
			return 0;
		}
	}
	for (;;) {
		int rv = mode == 0 ? getrpcent_r(&leg_re, leg_buf, leg_cap, &res)
		       : mode == 1 ? getrpcbyname_r(name, &leg_re, leg_buf, leg_cap, &res)
		                   : getrpcbynumber_r(num, &leg_re, leg_buf, leg_cap, &res);
		if (rv == 0)
			break;
		if (rv != ERANGE || leg_cap > SIZE_MAX / 2) {
			res = 0;
			break;
		}
		{
			char *nb = realloc(leg_buf, leg_cap * 2);
			if (!nb) {
				res = 0;
				break;
			}
			leg_buf = nb;
			leg_cap *= 2;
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
