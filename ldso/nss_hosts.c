#define _GNU_SOURCE
#include <nss.h>
#include <dlfcn.h>
#include <errno.h>
#include <netdb.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include "../src/network/lookup.h"
#include "libc.h"
#include "lock.h"
#include "pthread_impl.h"

enum {
	NSS_PRIV_SUCCESS = 0,
	NSS_PRIV_NOTFOUND = 1,
	NSS_PRIV_UNAVAIL = 2,
	NSS_PRIV_TRYAGAIN = 3
};

struct nss_mod {
	struct nss_mod *next;
	char name[64];
	void *handle;
	nss_gethostbyname4_r *fn4;
	nss_gethostbyname3_r *fn3;
	nss_gethostbyname2_r *fn2;
	int unavail;
};

static volatile int mod_lock[1];
static struct nss_mod *mod_list;

static int get_nss_module(const char *svc, size_t len,
                          nss_gethostbyname4_r **fn4_out,
                          nss_gethostbyname3_r **fn3_out,
                          nss_gethostbyname2_r **fn2_out)
{
	struct nss_mod *m;
	size_t i;
	char soname[80], sym[96];
	void *h;
	nss_gethostbyname4_r *fn4 = 0;
	nss_gethostbyname3_r *fn3 = 0;
	nss_gethostbyname2_r *fn2 = 0;
	int unavail = 0;

	if (!svc || len == 0 || len >= sizeof(m->name))
		return -1;
	for (i = 0; i < len; i++) {
		if (svc[i] == '/' || svc[i] == '\0')
			return -1;
	}

	LOCK(mod_lock);
	for (m = mod_list; m; m = m->next) {
		if (!strncmp(m->name, svc, len) && m->name[len] == '\0') {
			if (m->unavail) {
				UNLOCK(mod_lock);
				return -1;
			}
			*fn4_out = m->fn4;
			*fn3_out = m->fn3;
			*fn2_out = m->fn2;
			UNLOCK(mod_lock);
			return 0;
		}
	}
	UNLOCK(mod_lock);

	/* "libnss_<svc>.so.2" */
	memcpy(soname, "libnss_", 7);
	memcpy(soname + 7, svc, len);
	memcpy(soname + 7 + len, ".so.2", 6);

	h = dlopen(soname, RTLD_LOCAL | RTLD_LAZY);
	if (!h) {
		dlerror();
		unavail = 1;
	} else {
		/* "_nss_<svc>_gethostbynameX_r" */
		memcpy(sym, "_nss_", 5);
		memcpy(sym + 5, svc, len);
		memcpy(sym + 5 + len, "_gethostbyname4_r", 18);
		fn4 = (nss_gethostbyname4_r *)dlsym(h, sym);

		sym[5 + len + 14] = '3';
		fn3 = (nss_gethostbyname3_r *)dlsym(h, sym);

		sym[5 + len + 14] = '2';
		fn2 = (nss_gethostbyname2_r *)dlsym(h, sym);

		if (!fn4 && !fn3 && !fn2) {
			dlerror();
			dlclose(h);
			h = 0;
			unavail = 1;
		} else {
			dlerror();
		}
	}

	m = calloc(1, sizeof *m);
	if (m) {
		memcpy(m->name, svc, len);
		m->handle = h;
		m->fn4 = fn4;
		m->fn3 = fn3;
		m->fn2 = fn2;
		m->unavail = unavail;

		LOCK(mod_lock);
		for (struct nss_mod *cur = mod_list; cur; cur = cur->next) {
			if (!strncmp(cur->name, svc, len) && cur->name[len] == '\0') {
				int cur_unavail = cur->unavail;
				if (!cur_unavail) {
					*fn4_out = cur->fn4;
					*fn3_out = cur->fn3;
					*fn2_out = cur->fn2;
				}
				UNLOCK(mod_lock);
				if (h) dlclose(h);
				free(m);
				return cur_unavail ? -1 : 0;
			}
		}
		m->next = mod_list;
		mod_list = m;
		UNLOCK(mod_lock);
	} else if (h && unavail) {
		dlclose(h);
	}

	if (unavail)
		return -1;
	*fn4_out = fn4;
	*fn3_out = fn3;
	*fn2_out = fn2;
	return 0;
}

static void set_canon_if_empty(char canon[static 256], const char *src, int *have_canon)
{
	size_t l;
	if (*have_canon || !src || !*src)
		return;
	l = strnlen(src, 256);
	if (l < 256) {
		memcpy(canon, src, l + 1);
		*have_canon = 1;
	}
}

static int probe_v4(nss_gethostbyname4_r *fn4, const char *name, int filter_af,
                    struct address *buf, int cap, char canon[static 256],
                    int *have_canon, int *out_cnt, int *out_err)
{
	size_t buflen = 1024;
	char *scratch = malloc(buflen);
	enum nss_status st;
	int err = 0, herr = 0;

	if (!scratch) {
		*out_err = EAI_MEMORY;
		return NSS_PRIV_UNAVAIL;
	}

	for (;;) {
		struct gaih_addrtuple *pat = 0;
		int32_t ttl = 0;
		err = 0;
		herr = 0;
		st = fn4(name, &pat, scratch, buflen, &err, &herr, &ttl);
		if (st == NSS_STATUS_TRYAGAIN && err == ERANGE) {
			char *nbuf;
			if (buflen >= (1U << 20)) {
				free(scratch);
				*out_err = EAI_AGAIN;
				return NSS_PRIV_TRYAGAIN;
			}
			nbuf = realloc(scratch, buflen * 2);
			if (!nbuf) {
				free(scratch);
				*out_err = EAI_MEMORY;
				return NSS_PRIV_UNAVAIL;
			}
			scratch = nbuf;
			buflen *= 2;
			continue;
		}
		if (st == NSS_STATUS_SUCCESS || st == NSS_STATUS_RETURN) {
			struct gaih_addrtuple *t;
			int cnt = 0, saw_other = 0;
			for (t = pat; t && cnt < cap; t = t->next) {
				if (t->family != AF_INET && t->family != AF_INET6)
					continue;
				if (filter_af != AF_UNSPEC && t->family != filter_af) {
					saw_other = 1;
					continue;
				}
				buf[cnt].family = t->family;
				buf[cnt].scopeid = (t->family == AF_INET6) ? t->scopeid : 0;
				buf[cnt].sortkey = 0;
				memcpy(buf[cnt].addr, t->addr,
				       t->family == AF_INET ? 4 : 16);
				cnt++;
				set_canon_if_empty(canon, t->name, have_canon);
			}
			free(scratch);
			if (cnt > 0) {
				*out_cnt += cnt;
				return NSS_PRIV_SUCCESS;
			}
			*out_err = saw_other ? EAI_NODATA : EAI_NONAME;
			return NSS_PRIV_NOTFOUND;
		}
		break;
	}

	free(scratch);
	if (st == NSS_STATUS_TRYAGAIN) {
		*out_err = EAI_AGAIN;
		return NSS_PRIV_TRYAGAIN;
	}
	if (st == NSS_STATUS_NOTFOUND) {
		*out_err = (herr == NO_DATA) ? EAI_NODATA : EAI_NONAME;
		return NSS_PRIV_NOTFOUND;
	}
	*out_err = EAI_FAIL;
	return NSS_PRIV_UNAVAIL;
}

static int probe_v2_v3(nss_gethostbyname3_r *fn3, nss_gethostbyname2_r *fn2,
                       const char *name, int af, struct address *buf, int cap,
                       char canon[static 256], int *have_canon,
                       int *out_cnt, int *out_err)
{
	size_t buflen = 1024;
	char *scratch = malloc(buflen);
	enum nss_status st;
	int err = 0, herr = 0;
	struct hostent he;
	char *canonp = 0;

	if (!scratch) {
		*out_err = EAI_MEMORY;
		return NSS_PRIV_UNAVAIL;
	}

	for (;;) {
		int32_t ttl = 0;
		memset(&he, 0, sizeof he);
		canonp = 0;
		err = 0;
		herr = 0;
		if (fn3)
			st = fn3(name, af, &he, scratch, buflen, &err, &herr, &ttl, &canonp);
		else
			st = fn2(name, af, &he, scratch, buflen, &err, &herr);

		if (st == NSS_STATUS_TRYAGAIN && err == ERANGE) {
			char *nbuf;
			if (buflen >= (1U << 20)) {
				free(scratch);
				*out_err = EAI_AGAIN;
				return NSS_PRIV_TRYAGAIN;
			}
			nbuf = realloc(scratch, buflen * 2);
			if (!nbuf) {
				free(scratch);
				*out_err = EAI_MEMORY;
				return NSS_PRIV_UNAVAIL;
			}
			scratch = nbuf;
			buflen *= 2;
			continue;
		}
		if (st == NSS_STATUS_SUCCESS || st == NSS_STATUS_RETURN) {
			int i, cnt = 0;
			int expected_len = (af == AF_INET6) ? 16 : 4;
			if (he.h_addrtype == af && he.h_length == expected_len && he.h_addr_list) {
				for (i = 0; he.h_addr_list[i] && cnt < cap; i++) {
					buf[cnt].family = af;
					buf[cnt].scopeid = 0;
					buf[cnt].sortkey = 0;
					memcpy(buf[cnt].addr, he.h_addr_list[i], (size_t)expected_len);
					cnt++;
				}
			}
			if (cnt > 0) {
				set_canon_if_empty(canon, canonp, have_canon);
				set_canon_if_empty(canon, he.h_name, have_canon);
			}
			free(scratch);
			if (cnt > 0) {
				*out_cnt += cnt;
				return NSS_PRIV_SUCCESS;
			}
			*out_err = EAI_NODATA;
			return NSS_PRIV_NOTFOUND;
		}
		break;
	}

	free(scratch);
	if (st == NSS_STATUS_TRYAGAIN) {
		*out_err = EAI_AGAIN;
		return NSS_PRIV_TRYAGAIN;
	}
	if (st == NSS_STATUS_NOTFOUND) {
		*out_err = (herr == NO_DATA) ? EAI_NODATA : EAI_NONAME;
		return NSS_PRIV_NOTFOUND;
	}
	*out_err = EAI_FAIL;
	return NSS_PRIV_UNAVAIL;
}

hidden int __nss_hosts_probe(const char *svc, size_t len, struct address *buf,
                             int cap, char canon[static 256], const char *name,
                             int family, int *out_cnt, int *out_err)
{
	pthread_t self;
	nss_gethostbyname4_r *fn4 = 0;
	nss_gethostbyname3_r *fn3 = 0;
	nss_gethostbyname2_r *fn2 = 0;
	int have_canon = 0;
	int st;

	*out_cnt = 0;
	*out_err = 0;

	if (libc.secure || cap <= 0 || !name)
		return NSS_PRIV_UNAVAIL;

	self = __pthread_self();
	if (self->nss_depth)
		return NSS_PRIV_UNAVAIL;

	self->nss_depth++;

	if (get_nss_module(svc, len, &fn4, &fn3, &fn2) < 0) {
		self->nss_depth--;
		return NSS_PRIV_UNAVAIL;
	}

	canon[0] = 0;

	if (family == AF_UNSPEC) {
		if (fn4) {
			st = probe_v4(fn4, name, AF_UNSPEC, buf, cap, canon,
			              &have_canon, out_cnt, out_err);
		} else {
			int st6, st4, err6 = 0, err4 = 0;
			st6 = probe_v2_v3(fn3, fn2, name, AF_INET6, buf, cap,
			                  canon, &have_canon, out_cnt, &err6);
			st4 = probe_v2_v3(fn3, fn2, name, AF_INET,
			                  buf + *out_cnt, cap - *out_cnt,
			                  canon, &have_canon, out_cnt, &err4);
			if (*out_cnt > 0) {
				st = NSS_PRIV_SUCCESS;
				*out_err = 0;
			} else if (st6 == NSS_PRIV_TRYAGAIN || st4 == NSS_PRIV_TRYAGAIN) {
				st = NSS_PRIV_TRYAGAIN;
				*out_err = EAI_AGAIN;
			} else if (st6 == NSS_PRIV_NOTFOUND || st4 == NSS_PRIV_NOTFOUND) {
				st = NSS_PRIV_NOTFOUND;
				*out_err = (err6 == EAI_NODATA || err4 == EAI_NODATA)
					? EAI_NODATA : EAI_NONAME;
			} else {
				st = NSS_PRIV_UNAVAIL;
				*out_err = EAI_FAIL;
			}
		}
	} else {
		if (fn3 || fn2)
			st = probe_v2_v3(fn3, fn2, name, family, buf, cap,
			                 canon, &have_canon, out_cnt, out_err);
		else
			st = probe_v4(fn4, name, family, buf, cap, canon,
			              &have_canon, out_cnt, out_err);
	}

	self->nss_depth--;
	return st;
}
