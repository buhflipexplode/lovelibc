#define _GNU_SOURCE
#include "pwf.h"
#include <grp.h>
#include <string.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <byteswap.h>
#include <errno.h>
#include "nscd.h"
#include "nss_impl.h"

struct initgr_nss_ctx {
	const char *user;
	gid_t gid;
	gid_t **dyn_groups;
	long *dyn_n;
	long *dyn_cap;
	char **buf;
	size_t *size;
	char ***mem;
	size_t *nmem;
	int rv;
};

static int initgr_add_gid(gid_t **arr, long *cnt, long *cap, gid_t g)
{
	long i;
	for (i = 0; i < *cnt; i++)
		if ((*arr)[i] == g) return 0;
	if (*cnt >= *cap) {
		long ncap = *cap ? *cap * 2 : 16;
		gid_t *na = realloc(*arr, (size_t)ncap * sizeof(gid_t));
		if (!na) return ENOMEM;
		*arr = na;
		*cap = ncap;
	}
	(*arr)[(*cnt)++] = g;
	return 0;
}

static int initgr_nss_cb(const char *svc, size_t len, const int act[4], void *arg)
{
	struct initgr_nss_ctx *ctx = arg;
	int st = NSS_DB_NOTFOUND;

	if (len == 5 && !memcmp(svc, "files", 5)) {
		FILE *f = fopen("/etc/group", "rbe");
		if (!f && errno != ENOENT && errno != ENOTDIR) {
			ctx->rv = errno;
			st = NSS_DB_UNAVAIL;
		} else if (f) {
			struct group gr;
			struct group *res;
			int rv;
			ssize_t i;
			int found_any = 0;
			while (!(rv = __getgrent_a(f, &gr, ctx->buf, ctx->size, ctx->mem, ctx->nmem, &res)) && res) {
				for (i = 0; gr.gr_mem[i] && strcmp(ctx->user, gr.gr_mem[i]); i++);
				if (!gr.gr_mem[i]) continue;
				if (initgr_add_gid(ctx->dyn_groups, ctx->dyn_n, ctx->dyn_cap, gr.gr_gid)) {
					rv = ENOMEM;
					break;
				}
				found_any = 1;
			}
			fclose(f);
			if (rv) {
				ctx->rv = rv;
				st = NSS_DB_UNAVAIL;
			} else {
				st = found_any ? NSS_DB_SUCCESS : NSS_DB_NOTFOUND;
			}
		}
	} else {
		st = __nss_initgroups_lookup(svc, len, ctx->user, ctx->gid,
		                             ctx->dyn_groups, ctx->dyn_n, ctx->dyn_cap);
	}
	if (ctx->rv) return 1;
	if (st == NSS_DB_SUCCESS && act[st] == NSS_DB_ACT_MERGE) return 0;
	if (act[st] == NSS_DB_ACT_RETURN) return 1;
	return 0;
}

int getgrouplist(const char *user, gid_t gid, gid_t *groups, int *ngroups)
{
	int nlim, ret = -1;
	ssize_t i, n = 0;
	FILE *f;
	int swap = 0;
	int32_t resp[INITGR_LEN];
	uint32_t *nscdbuf = 0;
	char *buf = 0;
	char **mem = 0;
	size_t nmem = 0;
	size_t size = 0;
	gid_t *dyn_groups = malloc(16 * sizeof(gid_t));
	long dyn_n = 1, dyn_cap = 16;

	if (!dyn_groups) return -1;
	dyn_groups[0] = gid;
	nlim = *ngroups;

	f = __nscd_query(GETINITGR, user, resp, sizeof resp, &swap);
	if (!f) goto cleanup;
	if (resp[INITGRFOUND]) {
		nscdbuf = calloc(resp[INITGRNGRPS], sizeof(uint32_t));
		if (!nscdbuf) goto cleanup;
		size_t nbytes = sizeof(*nscdbuf)*resp[INITGRNGRPS];
		if (nbytes && !fread(nscdbuf, nbytes, 1, f)) {
			if (!ferror(f)) errno = EIO;
			goto cleanup;
		}
		if (swap) {
			for (i = 0; i < resp[INITGRNGRPS]; i++)
				nscdbuf[i] = bswap_32(nscdbuf[i]);
		}
	}
	fclose(f);
	f = 0;

	struct initgr_nss_ctx ctx = {
		.user = user, .gid = gid,
		.dyn_groups = &dyn_groups, .dyn_n = &dyn_n, .dyn_cap = &dyn_cap,
		.buf = &buf, .size = &size, .mem = &mem, .nmem = &nmem, .rv = 0,
	};
	__nss_walk_db("group", "files", initgr_nss_cb, &ctx);
	if (ctx.rv) {
		errno = ctx.rv;
		goto cleanup;
	}

	if (nscdbuf) {
		for (i = 0; i < resp[INITGRNGRPS]; i++) {
			if (initgr_add_gid(&dyn_groups, &dyn_n, &dyn_cap, nscdbuf[i]))
				goto cleanup;
		}
	}

	n = dyn_n;
	for (i = 0; i < dyn_n && i < nlim; i++)
		groups[i] = dyn_groups[i];

	ret = n > nlim ? -1 : (int)n;
	*ngroups = (int)n;

cleanup:
	if (f) fclose(f);
	free(dyn_groups);
	free(nscdbuf);
	free(buf);
	free(mem);
	return ret;
}
