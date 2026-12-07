#define _GNU_SOURCE
#include <dlfcn.h>
#include <link.h>
#include <stddef.h>
#include "dl_find_object.h"
#include "libc.h"

/* Static-executable fallback for _dl_find_object() via dl_iterate_phdr()
 * (overridden in shared libc.so by ldso/dl_inspect.c). */
struct find_ctx {
	uintptr_t addr;
	struct dl_find_object *out;
	int found;
};

static int find_cb(struct dl_phdr_info *info, size_t size, void *data)
{
	struct find_ctx *ctx = data;
	(void)size;
	if (__dl_match_phdrs(ctx->addr, (uintptr_t)info->dlpi_addr,
	    info->dlpi_phdr, info->dlpi_phnum, sizeof *info->dlpi_phdr,
	    0, ctx->out) == 0) {
		ctx->found = 1;
		return 1;
	}
	return 0;
}

static int static_dl_find_object(void *addr, struct dl_find_object *result)
{
	struct find_ctx ctx = { (uintptr_t)addr, result, 0 };
	if (!addr || !result)
		return -1;
	dl_iterate_phdr(find_cb, &ctx);
	return ctx.found ? 0 : -1;
}

weak_alias(static_dl_find_object, _dl_find_object);
