#define _GNU_SOURCE
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lock.h"

#define NETGROUP_PATH "/etc/netgroup"
#define NETGROUP_MAX_DEPTH 128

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

static void free_defs(struct ng_defs *defs)
{
	size_t i;
	for (i = 0; i < defs->count; i++) {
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
	size_t i;
	for (i = 0; i < ng_count; i++) {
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

	if (ng_count == ng_cap) {
		size_t ncap = ng_cap ? ng_cap * 2 : 16;
		struct ng_triple *ni;
		if (ncap > SIZE_MAX / sizeof(*ni)) {
			free(hs);
			free(us);
			free(ds);
			return -1;
		}
		ni = realloc(ng_entries, ncap * sizeof(*ni));
		if (!ni) {
			free(hs);
			free(us);
			free(ds);
			return -1;
		}
		ng_entries = ni;
		ng_cap = ncap;
	}
	ng_entries[ng_count].host = hs;
	ng_entries[ng_count].user = us;
	ng_entries[ng_count].domain = ds;
	ng_count++;
	return 0;
}

static int read_logical_line(FILE *f, char **buf, size_t *cap,
	char **phys, size_t *phys_cap)
{
	size_t len = 0;
	int got_any = 0;

	for (;;) {
		ssize_t r = getline(phys, phys_cap, f);
		size_t plen;
		char *comment;
		int cont = 0;

		if (r < 0)
			return got_any ? 1 : 0;
		got_any = 1;
		plen = (size_t)r;
		while (plen && ((*phys)[plen - 1] == '\n' || (*phys)[plen - 1] == '\r'))
			plen--;
		(*phys)[plen] = 0;

		comment = strchr(*phys, '#');
		if (comment) {
			*comment = 0;
			plen = (size_t)(comment - *phys);
		} else if (plen && (*phys)[plen - 1] == '\\') {
			cont = 1;
			plen--;
		}

		if (len + plen + 1 > *cap) {
			size_t ncap = *cap ? *cap : 256;
			char *nb;
			while (ncap < len + plen + 1) {
				if (ncap > SIZE_MAX / 2)
					return -1;
				ncap *= 2;
			}
			nb = realloc(*buf, ncap);
			if (!nb)
				return -1;
			*buf = nb;
			*cap = ncap;
		}
		if (plen)
			memcpy(*buf + len, *phys, plen);
		len += plen;
		(*buf)[len] = 0;

		if (!cont || len >= (1U << 20))
			return 1;
	}
}

static int load_netgroup_defs(struct ng_defs *defs)
{
	FILE *f;
	char *line = 0, *phys = 0;
	size_t cap = 0, phys_cap = 0;
	int status = 0;

	defs->items = 0;
	defs->count = 0;
	defs->cap = 0;

	f = fopen(NETGROUP_PATH, "rbe");
	if (!f)
		return -1;

	for (;;) {
		int rr = read_logical_line(f, &line, &cap, &phys, &phys_cap);
		char *p, *name_start, *name_end;
		if (rr < 0) {
			status = -1;
			break;
		}
		if (rr == 0)
			break;
		p = line;
		while (is_ws(*p))
			p++;
		if (!*p)
			continue;
		name_start = p;
		while (*p && !is_ws(*p))
			p++;
		name_end = p;
		while (is_ws(*p))
			p++;

		if (defs->count == defs->cap) {
			size_t ncap = defs->cap ? defs->cap * 2 : 16;
			struct ng_def *ni;
			if (ncap > SIZE_MAX / sizeof(*ni)) {
				status = -1;
				break;
			}
			ni = realloc(defs->items, ncap * sizeof(*ni));
			if (!ni) {
				status = -1;
				break;
			}
			defs->items = ni;
			defs->cap = ncap;
		}
		defs->items[defs->count].name = dup_slice(name_start, (size_t)(name_end - name_start));
		defs->items[defs->count].body = dup_slice(p, strlen(p));
		if (!defs->items[defs->count].name || !defs->items[defs->count].body) {
			free(defs->items[defs->count].name);
			free(defs->items[defs->count].body);
			status = -1;
			break;
		}
		defs->count++;
	}

	free(line);
	free(phys);
	fclose(f);
	if (status < 0)
		free_defs(defs);
	return status;
}

static int expand_group(const struct ng_defs *defs, uint8_t *on_stack,
	const char *target, size_t depth, struct ng_query *query, int *found)
{
	size_t i;

	if (depth >= NETGROUP_MAX_DEPTH)
		return 0;

	for (i = 0; i < defs->count; i++) {
		const char *p;
		if (strcmp(defs->items[i].name, target) != 0)
			continue;
		if (found)
			*found = 1;
		if (on_stack[i])
			continue;

		on_stack[i] = 1;
		p = defs->items[i].body;
		while (*p) {
			while (is_ws(*p))
				p++;
			if (!*p)
				break;
			if (*p == '(') {
				const char *close = strchr(p + 1, ')');
				const char *c1, *c2;
				struct ng_slice h, u, d;

				if (!close)
					break;
				c1 = memchr(p + 1, ',', (size_t)(close - (p + 1)));
				c2 = c1 ? memchr(c1 + 1, ',', (size_t)(close - (c1 + 1))) : 0;
				if (c1 && c2 && !memchr(c2 + 1, ',', (size_t)(close - (c2 + 1)))) {
					trim_slice(p + 1, c1, &h);
					trim_slice(c1 + 1, c2, &u);
					trim_slice(c2 + 1, close, &d);
					if (query) {
						if (slice_matches(&h, query->host)
						 && slice_matches(&u, query->user)
						 && slice_matches(&d, query->domain)) {
							query->matched = 1;
							on_stack[i] = 0;
							return 0;
						}
					} else if (push_ng_triple(&h, &u, &d) < 0) {
						on_stack[i] = 0;
						return -1;
					}
				}
				p = close + 1;
			} else {
				const char *sub_start = p;
				size_t sub_len;
				char stack_tok[256];
				char *sub = stack_tok;
				int r;

				while (*p && !is_ws(*p) && *p != '(')
					p++;
				sub_len = (size_t)(p - sub_start);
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
				r = expand_group(defs, on_stack, sub, depth + 1, query, 0);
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
	uint8_t *on_stack = 0;
	int cs, found = 0, rv = 0;

	if (!netgroup || !*netgroup)
		return 0;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	LOCK(netgroup_lock);
	free_ng_entries_unlocked();

	if (load_netgroup_defs(&defs) == 0) {
		if (defs.count > 0) {
			on_stack = calloc(defs.count, 1);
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
		size_t need = hl + ul + dl;

		if (buflen < need) {
			rv = ERANGE;
			errno = ERANGE;
		} else {
			char *dst = buf;
			if (hl) {
				*hostp = dst;
				memcpy(dst, t->host, hl);
				dst += hl;
			} else {
				*hostp = 0;
			}
			if (ul) {
				*userp = dst;
				memcpy(dst, t->user, ul);
				dst += ul;
			} else {
				*userp = 0;
			}
			if (dl) {
				*domainp = dst;
				memcpy(dst, t->domain, dl);
			} else {
				*domainp = 0;
			}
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
		ng_leg_cap = 256;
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
		{
			char *nb = realloc(ng_leg_buf, ng_leg_cap * 2);
			if (!nb) {
				rv = 0;
				break;
			}
			ng_leg_buf = nb;
			ng_leg_cap *= 2;
		}
	}

	UNLOCK(netgroup_leg_lock);
	pthread_setcancelstate(cs, 0);
	return rv;
}

int innetgr(const char *netgroup, const char *host, const char *user,
	const char *domain)
{
	struct ng_defs defs;
	struct ng_query query;
	uint8_t *on_stack;
	int cs;

	if (!netgroup || !*netgroup)
		return 0;

	query.host = host;
	query.user = user;
	query.domain = domain;
	query.matched = 0;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	if (load_netgroup_defs(&defs) == 0) {
		if (defs.count > 0) {
			on_stack = calloc(defs.count, 1);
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
