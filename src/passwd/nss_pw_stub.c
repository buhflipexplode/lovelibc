#include "nss_impl.h"

static int stub_getpw(const char *svc, size_t len, const char *name, uid_t uid,
                      struct passwd *pw, char **buf, size_t *size, struct passwd **res)
{
	(void)svc; (void)len; (void)name; (void)uid; (void)pw; (void)buf; (void)size;
	*res = NULL;
	return NSS_DB_UNAVAIL;
}

static int stub_getgr(const char *svc, size_t len, const char *name, gid_t gid,
                      struct group *gr, char **buf, size_t *size, char ***mem,
                      size_t *nmem, struct group **res)
{
	(void)svc; (void)len; (void)name; (void)gid; (void)gr; (void)buf; (void)size;
	(void)mem; (void)nmem;
	*res = NULL;
	return NSS_DB_UNAVAIL;
}

static int stub_initgroups(const char *svc, size_t len, const char *user, gid_t gid,
                           gid_t **groups, long *ngroups, long *cap)
{
	(void)svc; (void)len; (void)user; (void)gid; (void)groups; (void)ngroups; (void)cap;
	return NSS_DB_UNAVAIL;
}

weak_alias(stub_getpw, __nss_getpw_lookup);
weak_alias(stub_getgr, __nss_getgr_lookup);
weak_alias(stub_initgroups, __nss_initgroups_lookup);
