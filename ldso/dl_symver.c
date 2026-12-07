#include "dynlink_impl.h"

#define SYMVER_NUM(maj, min, pat) \
	(((uint32_t)(maj) << 16) | ((uint32_t)(min) << 8) | (uint32_t)(pat))

#define VER_ALIGN_MASK 3U

/* Parse dot-separated ABI symbol version numbers (after the 6-byte version
 * prefix) into a comparable 24-bit integer so version-gated ABI splits (such
 * as C23 fromfp return types or literal-baud termios speed accessors) can
 * match exact version ranges. */
static int parse_symver_num(const char *ver, uint32_t *out)
{
	if (!ver || strncmp(ver, "GLIBC_", 6))
		return 0;
	const char *p = ver + 6;
	uint32_t parts[3] = { 0, 0, 0 };
	for (int i = 0; i < 3; i++) {
		uint32_t v = 0;
		if (*p < '0' || *p > '9')
			return 0;
		while (*p >= '0' && *p <= '9') {
			if (v > 255) return 0;
			v = v * 10 + (uint32_t)(*p++ - '0');
		}
		if (v > 255) return 0;
		parts[i] = v;
		if (*p == 0)
			break;
		if (*p != '.' || i == 2)
			return 0;
		p++;
	}
	if (*p != 0)
		return 0;
	*out = SYMVER_NUM(parts[0], parts[1], parts[2]);
	return 1;
}

/* Redirect versioned symbol lookups (SYMVER_EXACT / SYMVER_DLVSYM) against
 * libc.so when prebuilt ABI binaries expect different calling conventions or
 * struct layouts than unversioned POSIX/native callers:
 *   - strerror_r / basename: char*-returning variants vs POSIX/XPG signatures.
 *   - regcomp / regexec / regfree: int regoff_t + re_pattern_buffer ABI for
 *     versioned callers, preserving native regoff_t/regex_t for unversioned
 *     binaries.
 *   - cf*speed (>= 2.42): literal speed_t baud values vs CBAUD Bxxxx tokens.
 *   - fromfp* / ufromfp* (2.25..2.42): legacy intmax_t/uintmax_t return types
 *     prior to C23 floating-point return types in 2.43+. */
hidden const char *__dl_map_versioned_sym(const char *s, const struct symver_req *req)
{
	static const struct {
		const char *name;
		const char *target;
		uint32_t min_ver;
		uint32_t max_ver;
	} ver_map[] = {
		{ "strerror_r",   "__gnu_strerror_r",   0,                    ~0U },
		{ "basename",     "__gnu_basename",     0,                    ~0U },
		{ "regcomp",      "__lovelibc_regcomp", 0,                    ~0U },
		{ "regexec",      "__lovelibc_regexec", 0,                    ~0U },
		{ "regfree",      "__lovelibc_regfree", 0,                    ~0U },
		{ "cfgetospeed",  "cfgetobaud",         SYMVER_NUM(2, 42, 0), ~0U },
		{ "cfgetispeed",  "cfgetibaud",         SYMVER_NUM(2, 42, 0), ~0U },
		{ "cfsetospeed",  "cfsetobaud",         SYMVER_NUM(2, 42, 0), ~0U },
		{ "cfsetispeed",  "cfsetibaud",         SYMVER_NUM(2, 42, 0), ~0U },
		{ "cfsetspeed",   "cfsetbaud",          SYMVER_NUM(2, 42, 0), ~0U },
		{ "fromfp",       "__fromfp_int",       SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "fromfpf",      "__fromfpf_int",      SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "fromfpl",      "__fromfpl_int",      SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "fromfpf128",   "__fromfpf128_int",   SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "ufromfp",      "__ufromfp_int",      SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "ufromfpf",     "__ufromfpf_int",     SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "ufromfpl",     "__ufromfpl_int",     SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "ufromfpf128",  "__ufromfpf128_int",  SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "fromfpx",      "__fromfpx_int",      SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "fromfpxf",     "__fromfpxf_int",     SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "fromfpxl",     "__fromfpxl_int",     SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "fromfpxf128",  "__fromfpxf128_int",  SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "ufromfpx",     "__ufromfpx_int",     SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "ufromfpxf",    "__ufromfpxf_int",    SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "ufromfpxl",    "__ufromfpxl_int",    SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
		{ "ufromfpxf128", "__ufromfpxf128_int", SYMVER_NUM(2, 25, 0), SYMVER_NUM(2, 42, 255) },
	};

	switch (s[0]) {
	case 'b': case 'c': case 'f': case 'r': case 's': case 'u':
		break;
	default:
		return 0;
	}

	uint32_t ver = 0;
	int ver_parsed = -1;
	for (size_t i = 0; i < countof(ver_map); i++) {
		if (ver_map[i].name[0] != s[0] || strcmp(s, ver_map[i].name))
			continue;
		if (ver_map[i].min_ver == 0 && ver_map[i].max_ver == ~0U)
			return ver_map[i].target;
		if (ver_parsed < 0)
			ver_parsed = parse_symver_num(req->name, &ver);
		if (ver_parsed && ver >= ver_map[i].min_ver && ver <= ver_map[i].max_ver)
			return ver_map[i].target;
	}
	return 0;
}

static struct symdef get_lfs64(const char *name)
{
	static const char lfs64_list[] =
		"aio_cancel\0aio_error\0aio_fsync\0aio_read\0aio_return\0"
		"aio_suspend\0aio_write\0alphasort\0creat\0fallocate\0"
		"fgetpos\0fopen\0freopen\0fseeko\0fsetpos\0fstat\0"
		"fstatat\0fstatfs\0fstatvfs\0ftello\0ftruncate\0ftw\0"
		"getdents\0getrlimit\0glob\0globfree\0lio_listio\0"
		"lockf\0lseek\0lstat\0mkostemp\0mkostemps\0mkstemp\0"
		"mkstemps\0mmap\0nftw\0open\0openat\0posix_fadvise\0"
		"posix_fallocate\0pread\0preadv\0prlimit\0pwrite\0"
		"pwritev\0readdir\0scandir\0sendfile\0setrlimit\0"
		"stat\0statfs\0statvfs\0tmpfile\0truncate\0versionsort\0"
		"__fxstat\0__fxstatat\0__lxstat\0__xstat\0";

	if (!strcmp(name, "readdir64_r"))
		return __dl_find_sym_single(&__dl_ldso, "readdir_r", 1, 0);
	size_t l = strnlen(name, 18);
	if (l < 2 || name[l - 2] != '6' || name[l - 1] != '4' || name[l])
		return (struct symdef){ 0 };
	for (const char *p = lfs64_list; *p; p++) {
		if (!strncmp(name, p, l - 2) && !p[l - 2])
			return __dl_find_sym_single(&__dl_ldso, p, 1, 0);
		while (*p) p++;
	}
	return (struct symdef){ 0 };
}

/* Handle post-lookup relocation compatibility fallbacks and i386 32-bit off_t /
 * rlim_t ABI remapping for versioned external binaries. */
hidden struct symdef __dl_resolve_compat_sym(struct dso *dso, const char *name, const struct symver_req *req)
{
	struct symdef def = { 0 };
	(void)dso;
	(void)req;

	def = get_lfs64(name);
	if (!def.sym && strcmp(name, "__dn_expand") == 0)
		def = __dl_find_sym_single(&__dl_ldso, "dn_expand", 1, 0);
	return def;
}

#ifdef __i386__
/* On 32-bit x86, native lovelibc symbols use 64-bit off_t/ino_t/rlim_t, while
 * versioned external i386 binaries calling non-*64 symbols expect 32-bit
 * file-offset and rlimit layouts. */
hidden struct symdef __dl_remap_i386_abi32(const char *name, struct symdef def)
{
	static const struct {
		const char *from;
		const char *to;
	} abi32_map[] = {
		{ "getrlimit",       "__rlim32_getrlimit" },
		{ "setrlimit",       "__rlim32_setrlimit" },
		{ "stat",            "__abi32_stat" },
		{ "lstat",           "__abi32_lstat" },
		{ "fstat",           "__abi32_fstat" },
		{ "fstatat",         "__abi32_fstatat" },
		{ "statfs",          "__abi32_statfs" },
		{ "fstatfs",         "__abi32_fstatfs" },
		{ "statvfs",         "__abi32_statvfs" },
		{ "fstatvfs",        "__abi32_fstatvfs" },
		{ "ftruncate",       "__abi32_ftruncate" },
		{ "truncate",        "__abi32_truncate" },
		{ "lseek",           "__abi32_lseek" },
		{ "mmap",            "__abi32_mmap" },
		{ "pread",           "__abi32_pread" },
		{ "pwrite",          "__abi32_pwrite" },
		{ "fseeko",          "__abi32_fseeko" },
		{ "ftello",          "__abi32_ftello" },
		{ "lockf",           "__abi32_lockf" },
		{ "posix_fadvise",   "__abi32_posix_fadvise" },
		{ "posix_fallocate", "__abi32_posix_fallocate" },
		{ "fallocate",       "__abi32_fallocate" },
		{ "sendfile",        "__abi32_sendfile" },
		{ "preadv",          "__abi32_preadv" },
		{ "pwritev",         "__abi32_pwritev" },
	};

	for (size_t k = 0; k < countof(abi32_map); k++) {
		if (strcmp(name, abi32_map[k].from) == 0)
			return __dl_find_sym_single(&__dl_ldso, abi32_map[k].to, 1, 0);
	}
	return def;
}
#endif

static int ver_ptr_ok(const struct dso *p, const void *ptr, size_t sz)
{
	if (!ptr || ((uintptr_t)ptr & VER_ALIGN_MASK))
		return 0;
	if (!DL_FDPIC && p->map_len) {
		uintptr_t off = (uintptr_t)ptr - (uintptr_t)p->map;
		if (off >= p->map_len || p->map_len - off < sz)
			return 0;
	}
	return 1;
}

/* Advance a Verdef/Verdaux/Verneed/Vernaux byte-offset link with alignment,
 * overflow, and mapping bounds checks. Returns 1 on valid advance, 0 on end
 * of chain (delta == 0), and -1 on malformed input. */
static int ver_step(const struct dso *p, const void *cur, uint32_t delta,
                    size_t min_delta, size_t elem_sz, const void **out)
{
	if (!delta) {
		*out = 0;
		return 0;
	}
	if ((delta & VER_ALIGN_MASK) || delta < min_delta)
		return -1;
	uintptr_t next = (uintptr_t)cur + delta;
	if (next <= (uintptr_t)cur || !ver_ptr_ok(p, (const void *)next, elem_sz))
		return -1;
	*out = (const void *)next;
	return 1;
}

/* Validate and flatten ELF DT_VERDEF and DT_VERNEED chains into a flat
 * version-index table (p->verinfo[]) for O(1) lookup during relocation. */
hidden void __dl_parse_versions(struct dso *p)
{
	size_t max_ndx = 0;
	int do_def = p->verdef && (!p->has_verdefnum || p->verdefnum > 0);
	int do_need = p->verneed && (!p->has_verneednum || p->verneednum > 0);

	if (!do_def && !do_need) return;

	if (do_def) {
		const Verdef *vd = p->verdef;
		if (!ver_ptr_ok(p, vd, sizeof *vd)) goto bad;
		for (size_t i = 0; !p->has_verdefnum || i < p->verdefnum; i++) {
			if (vd->vd_version != VER_DEF_CURRENT) goto bad;
			if (!(vd->vd_flags & VER_FLG_BASE) && vd->vd_cnt == 0) goto bad;
			if (vd->vd_cnt > 0) {
				const void *auxp = 0;
				if (ver_step(p, vd, vd->vd_aux, sizeof *vd, sizeof(Verdaux), &auxp) <= 0)
					goto bad;
				const Verdaux *vda = auxp;
				for (size_t j = 0; j < vd->vd_cnt; j++) {
					if (!ver_str(p, vda->vda_name)) goto bad;
					if (j + 1 < vd->vd_cnt) {
						if (ver_step(p, vda, vda->vda_next, sizeof *vda, sizeof *vda, &auxp) <= 0)
							goto bad;
						vda = auxp;
					}
				}
			}
			if (!(vd->vd_flags & VER_FLG_BASE)) {
				uint16_t ndx = vd->vd_ndx & VERSYM_VERSION;
				if (ndx >= VER_NDX_BASE && ndx < VER_NDX_LORESERVE && ndx > max_ndx)
					max_ndx = ndx;
			}
			const void *nextp = 0;
			int st = ver_step(p, vd, vd->vd_next, sizeof *vd, sizeof *vd, &nextp);
			if (st < 0) goto bad;
			if (st == 0) break;
			vd = nextp;
		}
	}

	if (do_need) {
		const Verneed *vn = p->verneed;
		if (!ver_ptr_ok(p, vn, sizeof *vn)) goto bad;
		for (size_t i = 0; !p->has_verneednum || i < p->verneednum; i++) {
			if (vn->vn_version != VER_NEED_CURRENT) goto bad;
			if (!ver_str(p, vn->vn_file)) goto bad;
			if (vn->vn_cnt > 0) {
				const void *auxp = 0;
				if (ver_step(p, vn, vn->vn_aux, sizeof *vn, sizeof(Vernaux), &auxp) <= 0)
					goto bad;
				const Vernaux *vna = auxp;
				for (size_t j = 0; j < vn->vn_cnt; j++) {
					if (!ver_str(p, vna->vna_name)) goto bad;
					uint16_t ndx = vna->vna_other & VERSYM_VERSION;
					if (ndx >= VER_NDX_BASE && ndx < VER_NDX_LORESERVE && ndx > max_ndx)
						max_ndx = ndx;
					if (j + 1 < vn->vn_cnt) {
						if (ver_step(p, vna, vna->vna_next, sizeof *vna, sizeof *vna, &auxp) <= 0)
							goto bad;
						vna = auxp;
					}
				}
			}
			const void *nextp = 0;
			int st = ver_step(p, vn, vn->vn_next, sizeof *vn, sizeof *vn, &nextp);
			if (st < 0) goto bad;
			if (st == 0) break;
			vn = nextp;
		}
	}

	if (max_ndx < VER_NDX_BASE) return;

	p->verinfo = calloc(max_ndx + 1, sizeof *p->verinfo);
	if (!p->verinfo) {
		__dl_error("Error allocating symbol version table for %s", p->name);
		if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
		return;
	}
	p->nverinfo = max_ndx + 1;

	if (do_def) {
		const Verdef *vd = p->verdef;
		for (size_t i = 0; !p->has_verdefnum || i < p->verdefnum; i++) {
			if (!(vd->vd_flags & VER_FLG_BASE)) {
				uint16_t ndx = vd->vd_ndx & VERSYM_VERSION;
				if (ndx >= VER_NDX_BASE && ndx < p->nverinfo) {
					const Verdaux *vda = (const Verdaux *)((const char *)vd + vd->vd_aux);
					p->verinfo[ndx].name = p->strings + vda->vda_name;
					p->verinfo[ndx].file = 0;
					p->verinfo[ndx].hash = vd->vd_hash;
					p->verinfo[ndx].flags = vd->vd_flags;
					p->verinfo[ndx].is_def = 1;
				}
			}
			if (!vd->vd_next) break;
			vd = (const Verdef *)((const char *)vd + vd->vd_next);
		}
	}

	if (do_need) {
		const Verneed *vn = p->verneed;
		for (size_t i = 0; !p->has_verneednum || i < p->verneednum; i++) {
			const char *file = p->strings + vn->vn_file;
			if (vn->vn_cnt > 0) {
				const Vernaux *vna = (const Vernaux *)((const char *)vn + vn->vn_aux);
				for (size_t j = 0; j < vn->vn_cnt; j++) {
					uint16_t ndx = vna->vna_other & VERSYM_VERSION;
					if (ndx >= VER_NDX_BASE && ndx < p->nverinfo) {
						p->verinfo[ndx].name = p->strings + vna->vna_name;
						p->verinfo[ndx].file = file;
						p->verinfo[ndx].hash = vna->vna_hash;
						p->verinfo[ndx].flags = vna->vna_flags;
						p->verinfo[ndx].is_def = 0;
					}
					if (!vna->vna_next) break;
					vna = (const Vernaux *)((const char *)vna + vna->vna_next);
				}
			}
			if (!vn->vn_next) break;
			vn = (const Verneed *)((const char *)vn + vn->vn_next);
		}
	}
	return;

bad:
	__dl_error("Error parsing symbol version tables for %s", p->name);
	if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
}

static int dso_matches_name(const struct dso *d, const char *name)
{
	if (!d || !name) return 0;
	if (d->name && !strcmp(d->name, name)) return 1;
	if (d->shortname && !strcmp(d->shortname, name)) return 1;
	if (d->soname && !strcmp(d->soname, name)) return 1;
	if (d->name) {
		const char *base = strrchr(d->name, '/');
		base = base ? base + 1 : d->name;
		if (!strcmp(base, name)) return 1;
	}
	return 0;
}

static struct dso *find_verneed_dep(struct dso *req_dso, const char *vn_file)
{
	if (req_dso && req_dso->deps) {
		for (size_t i = 0; req_dso->deps[i]; i++) {
			if (dso_matches_name(req_dso->deps[i], vn_file))
				return req_dso->deps[i];
		}
	}
	Lmid_t nsid = req_dso ? req_dso->nsid : 0;
	for (struct dso *d = __dl_ns[nsid].head; d; d = d->next) {
		if (dso_matches_name(d, vn_file))
			return d;
	}
	if (dso_matches_name(&__dl_ldso, vn_file) || __dl_is_reserved_lib(vn_file))
		return &__dl_ldso;
	return 0;
}

static int has_verdef(const struct dso *dep, uint32_t hash, const char *name)
{
	const Verdef *vd = dep->verdef;
	for (size_t i = 0; !dep->has_verdefnum || i < dep->verdefnum; i++) {
		if (!(vd->vd_flags & VER_FLG_BASE) && vd->vd_hash == hash && vd->vd_cnt > 0) {
			const Verdaux *vda = (const Verdaux *)((const char *)vd + vd->vd_aux);
			if (!strcmp(dep->strings + vda->vda_name, name))
				return 1;
		}
		if (!vd->vd_next) break;
		vd = (const Verdef *)((const char *)vd + vd->vd_next);
	}
	return 0;
}

/* Verify that every non-weak DT_VERNEED entry of p is satisfied by its target
 * dependency when that dependency itself exports a DT_VERDEF table. Libraries
 * without DT_VERDEF (including libc.so, which satisfies ABI versions directly)
 * are accepted without error. */
hidden void __dl_check_verneed(struct dso *p)
{
	if (p->ver_checked) return;
	p->ver_checked = 1;
	if (!p->verneed || (p->has_verneednum && p->verneednum == 0) || !p->strings)
		return;
	DL_DBG(D_VERSIONS, "checking version needs for %s", p->name);

	const Verneed *vn = p->verneed;
	for (size_t i = 0; !p->has_verneednum || i < p->verneednum; i++) {
		const char *vn_file = p->strings + vn->vn_file;
		struct dso *dep = find_verneed_dep(p, vn_file);
		if (!dep && __dl_ldd_mode) goto next_vn;
		if (dep && (!dep->verdef || (dep->has_verdefnum && dep->verdefnum == 0)))
			goto next_vn;

		if (vn->vn_cnt > 0) {
			const Vernaux *vna = (const Vernaux *)((const char *)vn + vn->vn_aux);
			for (size_t j = 0; j < vn->vn_cnt; j++) {
				const char *vna_name = p->strings + vna->vna_name;
				if ((!dep || !has_verdef(dep, vna->vna_hash, vna_name))
				    && !(vna->vna_flags & VER_FLG_WEAK)) {
					__dl_error("Error loading shared library %s: version '%s' not found (required by %s)",
						vn_file, vna_name, p->name);
					if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
				}
				if (j + 1 < vn->vn_cnt) {
					if (!vna->vna_next) break;
					vna = (const Vernaux *)((const char *)vna + vna->vna_next);
				}
			}
		}
next_vn:
		if (!vn->vn_next) break;
		vn = (const Verneed *)((const char *)vn + vn->vn_next);
	}
}
