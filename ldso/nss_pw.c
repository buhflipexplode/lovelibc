/* Dynamic NSS passwd/group/initgroups module bridge for shared libc.so.
 *
 * Placed under ldso/ so tools/genmake.sh links it exclusively into libc.so,
 * overriding the no-op weak stubs in src/passwd/nss_pw_stub.c without pulling
 * dlopen/dlsym into static libc.a binaries. */

#undef _FORTIFY_SOURCE
#define _GNU_SOURCE
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <nss.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include "lock.h"
#include "nss_impl.h"
#include "pthread_impl.h"

#define NSS_MAX_MODS       16
#define NSS_MAX_ACTIVE     32
#define NSS_SVC_MAX        40
#define NSS_PW_INIT_BUFSZ  1024
#define NSS_GR_INIT_BUFSZ  2048
#define NSS_MAX_BUFSZ      (1024U * 1024U)

struct nss_mod_entry {
	char name[48];
	void *handle;
	int tried;
};

struct nss_active_slot {
	uintptr_t scope;
	pthread_t tid;
};

static volatile int mod_lock[1];
static struct nss_mod_entry mod_cache[NSS_MAX_MODS];

static volatile int active_lock[1];
static struct nss_active_slot active_slots[NSS_MAX_ACTIVE];

typedef int (*nss_getpwnam_fn)(const char *, struct passwd *, char *, size_t, int *);
typedef int (*nss_getpwuid_fn)(uid_t, struct passwd *, char *, size_t, int *);
typedef int (*nss_getgrnam_fn)(const char *, struct group *, char *, size_t, int *);
typedef int (*nss_getgrgid_fn)(gid_t, struct group *, char *, size_t, int *);
typedef int (*nss_initgroups_fn)(const char *, gid_t, long *, long *, gid_t **, long, int *);

static int is_safe_svc_name(const char *s, size_t len)
{
	if (!s || !len || len >= NSS_SVC_MAX)
		return 0;
	for (size_t i = 0; i < len; i++) {
		unsigned char c = (unsigned char)s[i];
		if (!(isalnum(c) || c == '_' || c == '-'))
			return 0;
	}
	return 1;
}

static void *open_nss_mod(const char *svc, size_t len)
{
	char soname[64];
	int i, slot = -1;
	void *h;

	if (!is_safe_svc_name(svc, len))
		return NULL;

	LOCK(mod_lock);
	for (i = 0; i < NSS_MAX_MODS; i++) {
		if (!mod_cache[i].tried) {
			if (slot < 0) slot = i;
			continue;
		}
		if (strlen(mod_cache[i].name) == len && !memcmp(mod_cache[i].name, svc, len)) {
			h = mod_cache[i].handle;
			UNLOCK(mod_lock);
			return h;
		}
	}
	UNLOCK(mod_lock);

	memcpy(soname, "libnss_", 7);
	memcpy(soname + 7, svc, len);
	memcpy(soname + 7 + len, ".so.2", 6);

	h = dlopen(soname, RTLD_LAZY | RTLD_LOCAL | RTLD_NODELETE);
	dlerror();

	LOCK(mod_lock);
	for (i = 0; i < NSS_MAX_MODS; i++) {
		if (mod_cache[i].tried &&
		    strlen(mod_cache[i].name) == len && !memcmp(mod_cache[i].name, svc, len)) {
			if (!mod_cache[i].handle && h)
				mod_cache[i].handle = h;
			h = mod_cache[i].handle;
			UNLOCK(mod_lock);
			return h;
		}
		if (!mod_cache[i].tried && slot < 0)
			slot = i;
	}
	if (slot >= 0) {
		memcpy(mod_cache[slot].name, svc, len);
		mod_cache[slot].name[len] = 0;
		mod_cache[slot].handle = h;
		mod_cache[slot].tried = 1;
	}
	UNLOCK(mod_lock);
	return h;
}

static void *open_nss_sym(const char *svc, size_t len, const char *suffix)
{
	char sym[128];
	void *h = open_nss_mod(svc, len);
	if (!h) return NULL;

	size_t slen = strlen(suffix) + 1;
	if (5 + len + slen > sizeof sym)
		return NULL;
	memcpy(sym, "_nss_", 5);
	memcpy(sym + 5, svc, len);
	memcpy(sym + 5 + len, suffix, slen);

	void *fn = dlsym(h, sym);
	dlerror();
	return fn;
}

/* Per-(thread, database) reentrancy guard so NSS modules that internally call
 * getpwnam/getgrnam cannot recurse infinitely back into themselves. */
static int nss_enter(uintptr_t scope)
{
	pthread_t self = (pthread_t)__pthread_self();
	int i, empty = -1;
	LOCK(active_lock);
	for (i = 0; i < NSS_MAX_ACTIVE; i++) {
		if (!active_slots[i].scope) {
			if (empty < 0) empty = i;
			continue;
		}
		if (active_slots[i].scope == scope && active_slots[i].tid == self) {
			UNLOCK(active_lock);
			return 0;
		}
	}
	if (empty >= 0) {
		active_slots[empty].scope = scope;
		active_slots[empty].tid = self;
	}
	UNLOCK(active_lock);
	return 1;
}

static void nss_leave(uintptr_t scope)
{
	pthread_t self = (pthread_t)__pthread_self();
	LOCK(active_lock);
	for (int i = 0; i < NSS_MAX_ACTIVE; i++) {
		if (active_slots[i].scope == scope && active_slots[i].tid == self) {
			active_slots[i].scope = 0;
			active_slots[i].tid = 0;
			break;
		}
	}
	UNLOCK(active_lock);
}

static int ensure_scratch_buf(char **buf, size_t *size, size_t min_len)
{
	size_t blen = *size >= min_len ? *size : min_len;
	char *sbuf = realloc(*buf, blen);
	if (!sbuf) {
		errno = ENOMEM;
		return -1;
	}
	*buf = sbuf;
	*size = blen;
	return 0;
}

static int grow_scratch_buf(char **buf, size_t *size)
{
	size_t nlen = *size * 2;
	char *nbuf = realloc(*buf, nlen);
	if (!nbuf) {
		errno = ENOMEM;
		return -1;
	}
	*buf = nbuf;
	*size = nlen;
	return 0;
}

static int map_nss_status(int st, int err, int propagate_err)
{
	if (st == NSS_STATUS_SUCCESS) return NSS_DB_SUCCESS;
	if (st == NSS_STATUS_NOTFOUND) return NSS_DB_NOTFOUND;
	if (st == NSS_STATUS_TRYAGAIN) {
		if (propagate_err && err) errno = err;
		return NSS_DB_TRYAGAIN;
	}
	return NSS_DB_UNAVAIL;
}

static int pack_pw(struct passwd *pw, char **buf, size_t *size)
{
	const char *s[5] = {
		pw->pw_name   ? pw->pw_name   : "",
		pw->pw_passwd ? pw->pw_passwd : "",
		pw->pw_gecos  ? pw->pw_gecos  : "",
		pw->pw_dir    ? pw->pw_dir    : "",
		pw->pw_shell  ? pw->pw_shell  : "",
	};
	size_t l[5], total = 0;
	for (int i = 0; i < 5; i++) {
		l[i] = strlen(s[i]) + 1;
		total += l[i];
	}
	char *packed = malloc(total);
	if (!packed) return ENOMEM;
	char *p = packed;
	memcpy(p, s[0], l[0]); pw->pw_name   = p; p += l[0];
	memcpy(p, s[1], l[1]); pw->pw_passwd = p; p += l[1];
	memcpy(p, s[2], l[2]); pw->pw_gecos  = p; p += l[2];
	memcpy(p, s[3], l[3]); pw->pw_dir    = p; p += l[3];
	memcpy(p, s[4], l[4]); pw->pw_shell  = p;
	free(*buf);
	*buf = packed;
	*size = total;
	return 0;
}

static int pack_gr(struct group *gr, char **buf, size_t *size, char ***mem, size_t *nmem)
{
	const char *nm = gr->gr_name   ? gr->gr_name   : "";
	const char *pw = gr->gr_passwd ? gr->gr_passwd : "";
	size_t nlen = strlen(nm) + 1;
	size_t plen = strlen(pw) + 1;
	size_t cnt = 0;
	if (gr->gr_mem) {
		while (gr->gr_mem[cnt]) cnt++;
	}

	size_t total = nlen + plen;
	for (size_t i = 0; i < cnt; i++)
		total += strlen(gr->gr_mem[i]) + 1;

	char *packed = malloc(total);
	if (!packed) return ENOMEM;
	char **new_mem = malloc((cnt + 1) * sizeof(char *));
	if (!new_mem) {
		free(packed);
		return ENOMEM;
	}

	char *p = packed;
	memcpy(p, nm, nlen); gr->gr_name   = p; p += nlen;
	memcpy(p, pw, plen); gr->gr_passwd = p; p += plen;
	for (size_t i = 0; i < cnt; i++) {
		size_t ml = strlen(gr->gr_mem[i]) + 1;
		memcpy(p, gr->gr_mem[i], ml);
		new_mem[i] = p;
		p += ml;
	}
	new_mem[cnt] = NULL;

	free(*mem);
	free(*buf);
	*mem = new_mem;
	*nmem = cnt + 1;
	*buf = packed;
	*size = total;
	gr->gr_mem = *mem;
	return 0;
}

hidden int __nss_getpw_lookup(const char *svc, size_t len, const char *name, uid_t uid,
                              struct passwd *pw, char **buf, size_t *size, struct passwd **res)
{
	static int scope_pw;

	*res = NULL;
	if (!is_safe_svc_name(svc, len) || !nss_enter((uintptr_t)&scope_pw))
		return NSS_DB_UNAVAIL;

	void *fn = open_nss_sym(svc, len, name ? "_getpwnam_r" : "_getpwuid_r");
	if (!fn) {
		nss_leave((uintptr_t)&scope_pw);
		return NSS_DB_UNAVAIL;
	}
	if (ensure_scratch_buf(buf, size, NSS_PW_INIT_BUFSZ) < 0) {
		nss_leave((uintptr_t)&scope_pw);
		return NSS_DB_TRYAGAIN;
	}

	for (;;) {
		int err = 0;
		memset(pw, 0, sizeof *pw);
		int st = name ? ((nss_getpwnam_fn)fn)(name, pw, *buf, *size, &err)
		              : ((nss_getpwuid_fn)fn)(uid, pw, *buf, *size, &err);
		if (st == NSS_STATUS_TRYAGAIN && err == ERANGE && *size < NSS_MAX_BUFSZ) {
			if (grow_scratch_buf(buf, size) < 0) {
				nss_leave((uintptr_t)&scope_pw);
				return NSS_DB_TRYAGAIN;
			}
			continue;
		}
		nss_leave((uintptr_t)&scope_pw);
		if (st == NSS_STATUS_SUCCESS) {
			int pr = pack_pw(pw, buf, size);
			if (pr) {
				errno = pr;
				return NSS_DB_TRYAGAIN;
			}
			*res = pw;
			return NSS_DB_SUCCESS;
		}
		return map_nss_status(st, err, 1);
	}
}

hidden int __nss_getgr_lookup(const char *svc, size_t len, const char *name, gid_t gid,
                              struct group *gr, char **buf, size_t *size,
                              char ***mem, size_t *nmem, struct group **res)
{
	static int scope_gr;

	*res = NULL;
	if (!is_safe_svc_name(svc, len) || !nss_enter((uintptr_t)&scope_gr))
		return NSS_DB_UNAVAIL;

	void *fn = open_nss_sym(svc, len, name ? "_getgrnam_r" : "_getgrgid_r");
	if (!fn) {
		nss_leave((uintptr_t)&scope_gr);
		return NSS_DB_UNAVAIL;
	}
	if (ensure_scratch_buf(buf, size, NSS_GR_INIT_BUFSZ) < 0) {
		nss_leave((uintptr_t)&scope_gr);
		return NSS_DB_TRYAGAIN;
	}

	for (;;) {
		int err = 0;
		memset(gr, 0, sizeof *gr);
		int st = name ? ((nss_getgrnam_fn)fn)(name, gr, *buf, *size, &err)
		              : ((nss_getgrgid_fn)fn)(gid, gr, *buf, *size, &err);
		if (st == NSS_STATUS_TRYAGAIN && err == ERANGE && *size < NSS_MAX_BUFSZ) {
			if (grow_scratch_buf(buf, size) < 0) {
				nss_leave((uintptr_t)&scope_gr);
				return NSS_DB_TRYAGAIN;
			}
			continue;
		}
		nss_leave((uintptr_t)&scope_gr);
		if (st == NSS_STATUS_SUCCESS) {
			int pr = pack_gr(gr, buf, size, mem, nmem);
			if (pr) {
				errno = pr;
				return NSS_DB_TRYAGAIN;
			}
			*res = gr;
			return NSS_DB_SUCCESS;
		}
		return map_nss_status(st, err, 1);
	}
}

hidden int __nss_initgroups_lookup(const char *svc, size_t len, const char *user, gid_t gid,
                                   gid_t **groups, long *ngroups, long *cap)
{
	static int scope_ig;

	if (!is_safe_svc_name(svc, len) || !nss_enter((uintptr_t)&scope_ig))
		return NSS_DB_UNAVAIL;

	nss_initgroups_fn fn = (nss_initgroups_fn)open_nss_sym(svc, len, "_initgroups_dyn");
	if (!fn) {
		nss_leave((uintptr_t)&scope_ig);
		return NSS_DB_UNAVAIL;
	}

	int err = 0;
	int st = fn(user, gid, ngroups, cap, groups, -1, &err);
	nss_leave((uintptr_t)&scope_ig);
	return map_nss_status(st, err, 0);
}
