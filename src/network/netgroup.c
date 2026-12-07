#define _GNU_SOURCE
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lock.h"

/*
 * /etc/netgroup parser and recursive group expander.
 *
 * Logical lines support backslash-newline continuation and '#' comments.
 * Group definitions may contain "(host, user, domain)" triples or nested
 * netgroup names. Mutual recursion and deep chains are bounded by an active
 * on_stack[] marker per definition plus NETGROUP_MAX_DEPTH.
 *
 * expand_group() operates in two modes:
 *   - query == NULL (setnetgrent): materializes every expanded triple into
 *     ng_entries[] for subsequent getnetgrent_r() iteration.
 *   - query != NULL (innetgr): evaluates wildcard/literal matches on the fly
 *     without heap-allocating triple arrays and short-circuits on first hit.
 */

#define NETGROUP_PATH "/etc/netgroup"

enum {
	NETGROUP_MAX_DEPTH = 128,
	NETGROUP_MAX_LINE  = 1U << 20,
	NG_INIT_CAP        = 16,
	NG_INIT_LINE_CAP   = 256,
	NG_STACK_TOK_CAP   = 256
};

struct ng_triple {
	char *host;
	char *user;
	char *domain;
};

struct ng_def {
	char *name;
	char *body;
};

struct ng_defs {
	struct ng_def *items;
	size_t count;
	size_t cap;
};

struct ng_query {
	const char *host;
	const char *user;
	const char *domain;
	int matched;
};

struct ng_slice {
	const char *s;
	size_t len;
};

static struct ng_triple *ng_entries;
static size_t ng_count;
static size_t ng_cap;
static size_t ng_cursor;

static char *ng_leg_buf;
static size_t ng_leg_cap;

static volatile int netgroup_lock[1];
static volatile int netgroup_leg_lock[1];

static int is_ws(char c)
{
	return c == ' ' || c == '\t';
}

static char *dup_slice(const char *s, size_t len)
{
	char *p = malloc(len + 1);
	if (!p)
		return 0;
	memcpy(p, s, len);
	p[len] = 0;
	return p;
}

static void trim_slice(const char *start, const char *end, struct ng_slice *out)
{
	while (start < end && is_ws(*start))
		start++;
	while (end > start && is_ws(end[-1]))
		end--;
	out->s = start;
	out->len = (size_t)(end - start);
}

static int slice_matches(const struct ng_slice *entry, const char *query)
{
	if (!entry->len || !query)
		return 1;
	return strlen(query) == entry->len && memcmp(entry->s, query, entry->len) == 0;
}

static int grow_buf(void **ptr, size_t *cap, size_t elem_sz)
{
	size_t ncap = *cap ? (*cap) * 2 : NG_INIT_CAP;
	if (ncap > SIZE_MAX / elem_sz)
		return -1;
	void *np = realloc(*ptr, ncap * elem_sz);
	if (!np)
		return -1;
	*ptr = np;
	*cap = ncap;
	return 0;
}

static void free_defs(struct ng_defs *defs)
{
	for (size_t i = 0; i < defs->count; i++) {
		free(defs->items[i].name);
		free(defs->items[i].body);
	}
	free(defs->items);
	defs->items = 0;
	defs->count = 0;
	defs->cap = 0;
}

static void free_ng_entries_unlocked(void)
{
	for (size_t i = 0; i < ng_count; i++) {
		free(ng_entries[i].host);
		free(ng_entries[i].user);
		free(ng_entries[i].domain);
	}
	free(ng_entries);
	ng_entries = 0;
	ng_count = 0;
	ng_cap = 0;
	ng_cursor = 0;
}

static int push_ng_triple(const struct ng_slice *h, const struct ng_slice *u,
	const struct ng_slice *d)
{
	char *hs = 0, *us = 0, *ds = 0;

	if (h->len && !(hs = dup_slice(h->s, h->len)))
		return -1;
	if (u->len && !(us = dup_slice(u->s, u->len))) {
		free(hs);
		return -1;
	}
	if (d->len && !(ds = dup_slice(d->s, d->len))) {
		free(hs);
		free(us);
		return -1;
	}
	if (ng_count == ng_cap &&
	    grow_buf((void **)&ng_entries, &ng_cap, sizeof(*ng_entries)) < 0) {
		free(hs);
		free(us);
		free(ds);
		return -1;
	}

	ng_entries[ng_count++] = (struct ng_triple){
		.host = hs,
		.user = us,
		.domain = ds,
	};
	return 0;
}

static int read_logical_line(FILE *f, char **buf, size_t *cap,
	char **phys, size_t *phys_cap)
{
	size_t len = 0;
	int got_any = 0;

	for (;;) {
		ssize_t r = getline(phys, phys_cap, f);
		if (r < 0)
			return got_any ? 1 : 0;
		got_any = 1;

		size_t plen = (size_t)r;
		while (plen && ((*phys)[plen - 1] == '\n' || (*phys)[plen - 1] == '\r'))
			plen--;
		(*phys)[plen] = 0;

		int cont = 0;
		char *comment = strchr(*phys, '#');
		if (comment) {
			*comment = 0;
			plen = (size_t)(comment - *phys);
		} else if (plen && (*phys)[plen - 1] == '\\') {
			cont = 1;
			plen--;
		}

		if (len + plen + 1 > *cap) {
			size_t ncap = *cap ? *cap : NG_INIT_LINE_CAP;
			while (ncap < len + plen + 1) {
				if (ncap > SIZE_MAX / 2)
					return -1;
				ncap *= 2;
			}
			char *nb = realloc(*buf, ncap);
			if (!nb)
				return -1;
			*buf = nb;
			*cap = ncap;
		}
		if (plen)
			memcpy(*buf + len, *phys, plen);
		len += plen;
		(*buf)[len] = 0;

		if (!cont || len >= NETGROUP_MAX_LINE)
			return 1;
	}
}

static int load_netgroup_defs(struct ng_defs *defs)
{
	char *line = 0, *phys = 0;
	size_t cap = 0, phys_cap = 0;
	int status = 0;

	*defs = (struct ng_defs){0};

	FILE *f = fopen(NETGROUP_PATH, "rbe");
	if (!f)
		return -1;

	for (;;) {
		int rr = read_logical_line(f, &line, &cap, &phys, &phys_cap);
		if (rr < 0) {
			status = -1;
			break;
		}
		if (rr == 0)
			break;

		char *p = line;
		while (is_ws(*p))
			p++;
		if (!*p)
			continue;

		char *name_start = p;
		while (*p && !is_ws(*p))
			p++;
		char *name_end = p;
		while (is_ws(*p))
			p++;

		if (defs->count == defs->cap &&
		    grow_buf((void **)&defs->items, &defs->cap, sizeof(*defs->items)) < 0) {
			status = -1;
			break;
		}

		char *nm = dup_slice(name_start, (size_t)(name_end - name_start));
		char *bd = dup_slice(p, strlen(p));
		if (!nm || !bd) {
			free(nm);
			free(bd);
			status = -1;
			break;
		}
		defs->items[defs->count++] = (struct ng_def){ .name = nm, .body = bd };
	}

	free(line);
	free(phys);
	fclose(f);
	if (status < 0)
		free_defs(defs);
	return status;
}

static int parse_triple_elem(const char **pp, struct ng_query *query)
{
	const char *p = *pp;
	const char *close = strchr(p + 1, ')');
	if (!close)
		return 0; /* malformed: caller stops scanning this body */

	*pp = close + 1;

	const char *c1 = memchr(p + 1, ',', (size_t)(close - (p + 1)));
	const char *c2 = c1 ? memchr(c1 + 1, ',', (size_t)(close - (c1 + 1))) : 0;
	if (!c1 || !c2 || memchr(c2 + 1, ',', (size_t)(close - (c2 + 1))))
		return 1; /* ignore malformed tuple with != 3 fields */

	struct ng_slice h, u, d;
	trim_slice(p + 1, c1, &h);
	trim_slice(c1 + 1, c2, &u);
	trim_slice(c2 + 1, close, &d);

	if (query) {
		if (slice_matches(&h, query->host) &&
		    slice_matches(&u, query->user) &&
		    slice_matches(&d, query->domain))
			query->matched = 1;
		return 1;
	}
	return push_ng_triple(&h, &u, &d) < 0 ? -1 : 1;
}

static int expand_group(const struct ng_defs *defs, uint8_t *on_stack,
	const char *target, size_t depth, struct ng_query *query, int *found)
{
	if (depth >= NETGROUP_MAX_DEPTH)
		return 0;

	for (size_t i = 0; i < defs->count; i++) {
		if (strcmp(defs->items[i].name, target) != 0)
			continue;
		if (found)
			*found = 1;
		if (on_stack[i])
			continue;

		on_stack[i] = 1;
		const char *p = defs->items[i].body;
		while (*p) {
			while (is_ws(*p))
				p++;
			if (!*p)
				break;

			if (*p == '(') {
				int tr = parse_triple_elem(&p, query);
				if (tr < 0) {
					on_stack[i] = 0;
					return -1;
				}
				if (tr == 0)
					break;
				if (query && query->matched) {
					on_stack[i] = 0;
					return 0;
				}
			} else {
				const char *sub_start = p;
				while (*p && !is_ws(*p) && *p != '(')
					p++;
				size_t sub_len = (size_t)(p - sub_start);

				char stack_tok[NG_STACK_TOK_CAP];
				char *sub = stack_tok;
				if (sub_len >= sizeof(stack_tok)) {
					sub = dup_slice(sub_start, sub_len);
					if (!sub) {
						on_stack[i] = 0;
						return -1;
					}
				} else {
					memcpy(stack_tok, sub_start, sub_len);
					stack_tok[sub_len] = 0;
				}

				int r = expand_group(defs, on_stack, sub, depth + 1, query, 0);
				if (sub != stack_tok)
					free(sub);
				if (r < 0 || (query && query->matched)) {
					on_stack[i] = 0;
					return r;
				}
			}
		}
		on_stack[i] = 0;
	}
	return 0;
}

int setnetgrent(const char *netgroup)
{
	struct ng_defs defs;
	int cs, found = 0, rv = 0;

	if (!netgroup || !*netgroup)
		return 0;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(netgroup_lock);
	free_ng_entries_unlocked();

	if (load_netgroup_defs(&defs) == 0) {
		if (defs.count > 0) {
			uint8_t *on_stack = calloc(defs.count, 1);
			if (on_stack) {
				if (expand_group(&defs, on_stack, netgroup, 0, 0, &found) == 0 && found)
					rv = 1;
				else
					free_ng_entries_unlocked();
				free(on_stack);
			}
		}
		free_defs(&defs);
	}

	UNLOCK(netgroup_lock);
	pthread_setcancelstate(cs, 0);
	return rv;
}

void endnetgrent(void)
{
	int cs;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(netgroup_lock);
	free_ng_entries_unlocked();
	UNLOCK(netgroup_lock);
	pthread_setcancelstate(cs, 0);
}

static char *pack_opt_field(char **dst, const char *src, size_t nbytes)
{
	if (!nbytes)
		return 0;
	char *out = *dst;
	memcpy(out, src, nbytes);
	*dst += nbytes;
	return out;
}

int getnetgrent_r(char **hostp, char **userp, char **domainp,
	char *buf, size_t buflen)
{
	int cs, rv = 0;

	if (!hostp || !userp || !domainp || (!buf && buflen)) {
		errno = EINVAL;
		return EINVAL;
	}

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(netgroup_lock);

	if (ng_cursor < ng_count) {
		const struct ng_triple *t = &ng_entries[ng_cursor];
		size_t hl = t->host ? strlen(t->host) + 1 : 0;
		size_t ul = t->user ? strlen(t->user) + 1 : 0;
		size_t dl = t->domain ? strlen(t->domain) + 1 : 0;

		if (buflen < hl + ul + dl) {
			rv = ERANGE;
			errno = ERANGE;
		} else {
			char *dst = buf;
			*hostp = pack_opt_field(&dst, t->host, hl);
			*userp = pack_opt_field(&dst, t->user, ul);
			*domainp = pack_opt_field(&dst, t->domain, dl);
			ng_cursor++;
			rv = 1;
		}
	} else {
		*hostp = 0;
		*userp = 0;
		*domainp = 0;
		rv = 0;
	}

	UNLOCK(netgroup_lock);
	pthread_setcancelstate(cs, 0);
	return rv;
}

int getnetgrent(char **hostp, char **userp, char **domainp)
{
	int cs, rv = 0;

	if (!hostp || !userp || !domainp) {
		errno = EINVAL;
		return 0;
	}

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(netgroup_leg_lock);

	if (!ng_leg_buf) {
		ng_leg_cap = NG_INIT_LINE_CAP;
		ng_leg_buf = malloc(ng_leg_cap);
		if (!ng_leg_buf) {
			ng_leg_cap = 0;
			UNLOCK(netgroup_leg_lock);
			pthread_setcancelstate(cs, 0);
			return 0;
		}
	}

	for (;;) {
		int r = getnetgrent_r(hostp, userp, domainp, ng_leg_buf, ng_leg_cap);
		if (r == 1 || r == 0) {
			rv = r;
			break;
		}
		if (r != ERANGE || ng_leg_cap > SIZE_MAX / 2) {
			rv = 0;
			break;
		}
		char *nb = realloc(ng_leg_buf, ng_leg_cap * 2);
		if (!nb) {
			rv = 0;
			break;
		}
		ng_leg_buf = nb;
		ng_leg_cap *= 2;
	}

	UNLOCK(netgroup_leg_lock);
	pthread_setcancelstate(cs, 0);
	return rv;
}

int innetgr(const char *netgroup, const char *host, const char *user,
	const char *domain)
{
	struct ng_defs defs;
	struct ng_query query = {
		.host = host,
		.user = user,
		.domain = domain,
		.matched = 0,
	};
	int cs;

	if (!netgroup || !*netgroup)
		return 0;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	if (load_netgroup_defs(&defs) == 0) {
		if (defs.count > 0) {
			uint8_t *on_stack = calloc(defs.count, 1);
			if (on_stack) {
				(void)expand_group(&defs, on_stack, netgroup, 0, &query, 0);
				free(on_stack);
			}
		}
		free_defs(&defs);
	}
	pthread_setcancelstate(cs, 0);
	return query.matched ? 1 : 0;
}
