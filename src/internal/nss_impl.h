#ifndef _NSS_IMPL_H
#define _NSS_IMPL_H

#include <stddef.h>
#include <stdint.h>
#include <pwd.h>
#include <grp.h>

enum {
	NSS_MOD_TRYAGAIN = -2,
	NSS_MOD_UNAVAIL  = -1,
	NSS_MOD_NOTFOUND = 0,
	NSS_MOD_SUCCESS  = 1,
	NSS_MOD_RETURN   = 2
};

enum {
	NSS_DB_SUCCESS  = 0,
	NSS_DB_NOTFOUND = 1,
	NSS_DB_UNAVAIL  = 2,
	NSS_DB_TRYAGAIN = 3
};

enum {
	NSS_DB_ACT_CONTINUE = 0,
	NSS_DB_ACT_RETURN   = 1,
	NSS_DB_ACT_MERGE    = 2
};

typedef int (*nss_svc_cb)(const char *svc, size_t len, const int act[4], void *ctx);

hidden void *__nss_open_module(const char *svc, size_t len);
hidden int __nss_enter(uintptr_t scope);
hidden void __nss_leave(uintptr_t scope);
hidden int __nss_walk_db(const char *db, const char *def_line, nss_svc_cb cb, void *ctx);

hidden int __nss_getpw_lookup(const char *svc, size_t len, const char *name, uid_t uid,
                              struct passwd *pw, char **buf, size_t *size, struct passwd **res);
hidden int __nss_getgr_lookup(const char *svc, size_t len, const char *name, gid_t gid,
                              struct group *gr, char **buf, size_t *size,
                              char ***mem, size_t *nmem, struct group **res);
hidden int __nss_initgroups_lookup(const char *svc, size_t len, const char *user, gid_t gid,
                                   gid_t **groups, long *ngroups, long *cap);

#endif
