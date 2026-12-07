#include "dynlink_impl.h"

typedef void (*stage3_func)(size_t *, size_t *);

static size_t __dl_page_size;
/* libc.h may define PAGE_SIZE dynamically via libc.page_size, which is not
 * populated until Stage 3; use ldso's Stage-2 page size when non-constant. */
#ifndef PAGESIZE
#undef PAGE_SIZE
#define PAGE_SIZE __dl_page_size
#endif

hidden struct dso __dl_ldso;
hidden struct dso_ns __dl_ns[TOTAL_NS_MAX];
hidden struct dso *__dl_app_dso;
hidden struct dso *__dl_fini_head;
hidden struct dso *__dl_lazy_head;
hidden unsigned long long __dl_gencnt;
hidden unsigned long long __dl_gencnt_subs;
hidden unsigned long __dl_cur_unload_gen;
hidden int __dl_runtime;
hidden int __dl_ldd_mode;
hidden int __dl_env_bind_now;
hidden int __dl_ldso_fail;
hidden int __dl_noload;
hidden int __dl_shutting_down;
hidden int __dl_initial_tls_ready;
hidden jmp_buf *__dl_rtld_fail;
hidden pthread_rwlock_t __dl_lock;
hidden pthread_mutex_t __dl_init_fini_lock;
hidden pthread_cond_t __dl_ctor_cond;
hidden volatile pthread_t __dl_wrlock_owner;
hidden struct dso *__dl_builtin_deps[2];
hidden struct dso *const __dl_no_deps[1];

hidden struct tls_slot __dl_app_tls_slot;
hidden struct tls_slot *__dl_tls_slots_head, *__dl_tls_slots_tail;
hidden struct tls_module *__dl_tls_tail;
hidden size_t __dl_tls_cnt, __dl_tls_offset, __dl_tls_align = offsetof(struct { char c; struct pthread pt; }, pt);
hidden size_t __dl_dtv_installed_cnt;
hidden size_t __dl_static_tls_offset, __dl_static_tls_limit;

/* Public debugger rendezvous symbols (must remain default visibility). */
struct r_debug _r_debug;
struct debug *_dl_debug_addr = (struct debug *)&_r_debug;

static struct builtin_tls {
	char c;
	struct pthread pt;
	void *space[16];
} builtin_tls[1];
#define MIN_TLS_ALIGN offsetof(struct builtin_tls, pt)

#define ADDEND_LIMIT 4096
static size_t *saved_addends, *apply_addends_to;

/* Bootstrap gates: both remain 0 during Stage 2 (__dls2) and Stage 2b (__dls2b)
 * so early ldso self-relocation never touches TLS, errno, stdio, or cross-TU
 * post-bootstrap helpers. */
static int stage3_ready;
static int err_ready;

static volatile int sym_deps_lock[1];
static struct dso *builtin_ctor_queue[4];
static struct dso **main_ctor_queue;
static struct fdpic_loadmap *app_loadmap;
static struct fdpic_dummy_loadmap app_dummy_loadmap;
static int dls_argc;
static char **dls_argv;
static int dls_preinit_done;

extern weak hidden char __ehdr_start[];

hidden void (*const __init_array_start)(void) = 0, (*const __fini_array_start)(void) = 0;
extern hidden void (*const __init_array_end)(void), (*const __fini_array_end)(void);
weak_alias(__init_array_start, __init_array_end);
weak_alias(__fini_array_start, __fini_array_end);

static void dl_vset_error(const char *fmt, va_list ap)
{
	if (!err_ready) return;
	if (!__dl_runtime) {
		vdprintf(2, fmt, ap);
		dprintf(2, "\n");
		__dl_ldso_fail = 1;
		return;
	}
	__dl_vseterr(fmt, ap);
}

static void dl_error_local(const char *fmt, ...)
{
	if (!err_ready) return;
	va_list ap;
	va_start(ap, fmt);
	dl_vset_error(fmt, ap);
	va_end(ap);
}

static void __dl_set_errno(int e)
{
	if (err_ready) errno = e;
}

hidden void __dl_error(const char *fmt, ...)
{
	if (!err_ready) return;
	va_list ap;
	va_start(ap, fmt);
	dl_vset_error(fmt, ap);
	va_end(ap);
}

/* Record runtime symbol dependencies from user -> provider so dlclose() keeps
 * provider alive while user remains mapped, even without a direct DT_NEEDED edge. */
hidden void __dl_add_sym_dep(struct dso *user, struct dso *provider)
{
	if (!user || !provider || user == provider || !user->runtime_loaded
	    || user->nsid != provider->nsid
	    || !provider->runtime_loaded || provider->nodelete)
		return;
	LOCK(sym_deps_lock);
	for (size_t i = 0; i < user->nsym_deps; i++) {
		if (user->sym_deps[i] == provider) {
			UNLOCK(sym_deps_lock);
			return;
		}
	}
	if (user->nsym_deps == user->cap_sym_deps) {
		size_t ncap = user->cap_sym_deps ? user->cap_sym_deps * 2 : 4;
		struct dso **tmp = realloc(user->sym_deps, ncap * sizeof *tmp);
		if (!tmp) {
			UNLOCK(sym_deps_lock);
			return;
		}
		user->sym_deps = tmp;
		user->cap_sym_deps = ncap;
	}
	user->sym_deps[user->nsym_deps++] = provider;
	UNLOCK(sym_deps_lock);
}

static struct tls_slot *find_tls_slot(size_t id)
{
	for (struct tls_slot *s = __dl_tls_slots_head; s; s = s->next)
		if (s->id == id) return s;
	return 0;
}

hidden void __dl_release_tls_slot(size_t id, size_t min_offset)
{
	struct tls_slot *s = find_tls_slot(id);
	if (!s) return;
	s->in_use = 0;
	s->gen++;
	s->owner = 0;
	s->mod.image = 0;
	s->mod.len = 0;
	s->mod.size = 0;
	if (min_offset && s->mod.offset > min_offset) {
		s->mod.offset = 0;
		s->alloc_size = 0;
		s->alloc_align = 0;
	}
}

hidden void __dl_rollback_tls(struct tls_module *orig_tls_tail, size_t orig_tls_cnt,
	size_t orig_tls_offset, size_t orig_tls_align, size_t orig_static_tls_offset)
{
	if (!orig_tls_tail) {
		for (struct tls_slot *s = __dl_tls_slots_head, *sn; s; s = sn) {
			sn = s->next;
			if (s != &__dl_app_tls_slot) free(s);
		}
		__dl_tls_slots_head = __dl_tls_slots_tail = 0;
		libc.tls_head = __dl_tls_tail = 0;
	} else {
		struct tls_slot *last = container_of(orig_tls_tail, struct tls_slot, mod);
		for (struct tls_slot *s = last->next, *sn; s; s = sn) {
			sn = s->next;
			if (s != &__dl_app_tls_slot) free(s);
		}
		last->next = 0;
		__dl_tls_slots_tail = last;
		__dl_tls_tail = orig_tls_tail;
		__dl_tls_tail->next = 0;
	}
	__dl_tls_cnt = orig_tls_cnt;
	__dl_tls_offset = orig_tls_offset;
	__dl_tls_align = orig_tls_align;
	__dl_static_tls_offset = orig_static_tls_offset;
}

static Sym *sysv_lookup(const char *s, uint32_t h, struct dso *dso, int need_def, const struct symver_req *req)
{
	size_t i;
	Sym *syms = dso->syms;
	Elf_Symndx *hashtab = dso->hashtab;
	char *strings = dso->strings;
	Sym *fallback = 0;
	size_t nfallback = 0;

	for (i = hashtab[2 + h % hashtab[0]]; i; i = hashtab[2 + hashtab[0] + i]) {
		if (strcmp(s, strings + syms[i].st_name))
			continue;
		if (!sym_matches_elf(syms + i, need_def))
			continue;
		int m = symver_classify(dso, i, syms + i, req);
		if (m == SYMVER_MATCH_EXACT) return syms + i;
		if (m == SYMVER_MATCH_FALLBACK) {
			if (!fallback) fallback = syms + i;
			nfallback++;
		}
	}
	if (req->mode == SYMVER_UNVER)
		return nfallback == 1 ? fallback : 0;
	return fallback;
}

static Sym *gnu_lookup(uint32_t h1, uint32_t *hashtab, struct dso *dso, const char *s, int need_def, const struct symver_req *req)
{
	uint32_t nbuckets = hashtab[0];
	uint32_t *buckets = hashtab + 4 + hashtab[2] * (sizeof(size_t) / 4);
	uint32_t i = buckets[h1 % nbuckets];

	if (!i) return 0;

	uint32_t *hashval = buckets + nbuckets + (i - hashtab[1]);
	Sym *fallback = 0;
	size_t nfallback = 0;

	for (h1 |= 1; ; i++) {
		uint32_t h2 = *hashval++;
		if ((h1 == (h2 | 1))
		    && !strcmp(s, dso->strings + dso->syms[i].st_name)
		    && sym_matches_elf(dso->syms + i, need_def)) {
			int m = symver_classify(dso, i, dso->syms + i, req);
			if (stage3_ready && DL_UNLIKELY((__dl_debug_mask & D_VERSIONS) != 0)) {
				if (req->mode == SYMVER_EXACT || req->mode == SYMVER_DLVSYM) {
					__dl_dbg(D_VERSIONS, "versioned lookup %s (%s) in %s: %s",
						s, req->name ? req->name : "", dso->name,
						m == SYMVER_MATCH_EXACT ? "match"
						: (m == SYMVER_MATCH_FALLBACK ? "fallback" : "miss"));
				}
			}
			if (m == SYMVER_MATCH_EXACT) return dso->syms + i;
			if (m == SYMVER_MATCH_FALLBACK) {
				if (!fallback) fallback = dso->syms + i;
				nfallback++;
			}
		}
		if (h2 & 1) break;
	}

	if (req->mode == SYMVER_UNVER)
		return nfallback == 1 ? fallback : 0;
	return fallback;
}

static Sym *gnu_lookup_filtered(uint32_t h1, uint32_t *hashtab, struct dso *dso,
	const char *s, uint32_t fofs, size_t fmask, int need_def, const struct symver_req *req)
{
	const size_t *bloomwords = (const void *)(hashtab + 4);
	size_t f = bloomwords[fofs & (hashtab[2] - 1)];
	if (!(f & fmask)) return 0;

	f >>= (h1 >> hashtab[3]) % (8 * sizeof f);
	if (!(f & 1)) return 0;

	return gnu_lookup(h1, hashtab, dso, s, need_def, req);
}

static Sym *lookup_dso_sym(struct dso *dso, const char *s, uint32_t *h,
	uint32_t gh, uint32_t gho, size_t ghm, int need_def, const struct symver_req *req)
{
	uint32_t *ght;
	uint32_t h_mapped = 0;
	if (stage3_ready && dso == &__dl_ldso &&
	    (req->mode == SYMVER_EXACT || req->mode == SYMVER_DLVSYM)) {
		const char *mapped = __dl_map_versioned_sym(s, req);
		if (mapped) {
			static const struct symver_req unreq = { .mode = SYMVER_UNVER };
			s = mapped;
			gh = gnu_hash(s);
			gho = gh / (8 * sizeof(size_t));
			ghm = 1UL << (gh % (8 * sizeof(size_t)));
			h = &h_mapped;
			req = &unreq;
		}
	}
	if ((ght = dso->ghashtab))
		return gnu_lookup_filtered(gh, ght, dso, s, gho, ghm, need_def, req);
	if (!*h) *h = sysv_hash(s);
	return sysv_lookup(s, *h, dso, need_def, req);
}

static DL_ALWAYS_INLINE struct symdef find_sym_ver_skip(struct dso *dso, struct dso *skip,
	const char *s, int need_def, int use_deps, const struct symver_req *req)
{
	static const struct symver_req unreq = { .mode = SYMVER_UNVER };
	if (!req) req = &unreq;
	uint32_t h = 0, gh = gnu_hash(s), gho = gh / (8 * sizeof(size_t));
	size_t ghm = 1UL << (gh % (8 * sizeof(size_t)));
	struct symdef def = { 0 };
	struct dso **deps = use_deps ? dso->deps : 0;
	for (; dso; dso = use_deps ? *deps++ : dso->syms_next) {
		if (dso == skip) continue;
		Sym *sym = lookup_dso_sym(dso, s, &h, gh, gho, ghm, need_def, req);
		if (!sym) continue;
		def.sym = sym;
		def.dso = dso;
		break;
	}
	return def;
}

static DL_ALWAYS_INLINE struct symdef find_sym_ver_local(struct dso *dso,
	const char *s, int need_def, int use_deps, const struct symver_req *req)
{
	return find_sym_ver_skip(dso, 0, s, need_def, use_deps, req);
}

static struct symdef find_sym_single_local(struct dso *dso, const char *s, int need_def, const struct symver_req *req)
{
	static const struct symver_req unreq = { .mode = SYMVER_UNVER };
	if (!req) req = &unreq;
	uint32_t h = 0, gh = gnu_hash(s), gho = gh / (8 * sizeof(size_t));
	size_t ghm = 1UL << (gh % (8 * sizeof(size_t)));
	Sym *sym = lookup_dso_sym(dso, s, &h, gh, gho, ghm, need_def, req);
	if (sym) return (struct symdef){ .sym = sym, .dso = dso };
	return (struct symdef){ 0 };
}

static struct symdef find_sym_ns_skip(Lmid_t nsid, struct dso *skip, const char *s, int need_def, const struct symver_req *req)
{
	struct symdef def = { 0 };
	if (__dl_ns[nsid].syms_head)
		def = find_sym_ver_skip(__dl_ns[nsid].syms_head, skip, s, need_def, 0, req);
	if (!def.sym && nsid > 0)
		def = find_sym_single_local(&__dl_ldso, s, need_def, req);
	return def;
}

static struct symdef find_sym_ns_local(Lmid_t nsid, const char *s, int need_def, const struct symver_req *req)
{
	return find_sym_ns_skip(nsid, 0, s, need_def, req);
}

static struct symdef find_sym_local(struct dso *dso, const char *s, int need_def)
{
	static const struct symver_req unreq = { .mode = SYMVER_UNVER };
	return find_sym_ver_local(dso, s, need_def, 0, &unreq);
}

hidden struct symdef __dl_find_sym(struct dso *dso, const char *s, int need_def)
{
	return find_sym_local(dso, s, need_def);
}

hidden struct symdef __dl_find_sym_ver(struct dso *dso, const char *s, int need_def,
	int use_deps, const struct symver_req *req)
{
	return find_sym_ver_local(dso, s, need_def, use_deps, req);
}

hidden struct symdef __dl_find_sym_single(struct dso *dso, const char *s, int need_def, const struct symver_req *req)
{
	return find_sym_single_local(dso, s, need_def, req);
}

hidden struct symdef __dl_find_sym_ns(Lmid_t nsid, const char *s, int need_def, const struct symver_req *req)
{
	return find_sym_ns_local(nsid, s, need_def, req);
}

hidden struct symdef __dl_find_sym_deep_next(struct dso *root, struct dso *caller,
	const char *s, const struct symver_req *req)
{
	uint32_t h = 0, gh = gnu_hash(s), gho = gh / (8 * sizeof(size_t));
	size_t ghm = 1UL << (gh % (8 * sizeof(size_t)));
	struct symdef def = { 0 };
	size_t prefix_end = 0;
	size_t start = 0;

	if (caller != root && root->deps) {
		for (; root->deps[prefix_end]; prefix_end++) {
			if (root->deps[prefix_end] == caller) {
				start = prefix_end + 1;
				prefix_end++;
				break;
			}
		}
	}

	for (size_t i = start; root->deps && root->deps[i]; i++) {
		Sym *sym = lookup_dso_sym(root->deps[i], s, &h, gh, gho, ghm, 0, req);
		if (sym) {
			def.sym = sym;
			def.dso = root->deps[i];
			return def;
		}
	}

	for (struct dso *d = __dl_ns[root->nsid].syms_head; d; d = d->syms_next) {
		int skip = (d == root || d == caller);
		for (size_t j = 0; !skip && j < prefix_end; j++)
			if (d == root->deps[j]) skip = 1;
		if (skip) continue;
		Sym *sym = lookup_dso_sym(d, s, &h, gh, gho, ghm, 0, req);
		if (sym) {
			def.sym = sym;
			def.dso = d;
			return def;
		}
	}
	if (!def.sym && root->nsid > 0)
		def = find_sym_single_local(&__dl_ldso, s, 0, req);
	return def;
}

static void decode_dyn_local(struct dso *p)
{
	size_t dyn[DYN_CNT];
	decode_vec(p->dynv, dyn, DYN_CNT);
	p->syms = laddr(p, dyn[DT_SYMTAB]);
	p->strings = laddr(p, dyn[DT_STRTAB]);
	p->strsz = (dyn[0] & (1 << DT_STRSZ)) ? dyn[DT_STRSZ] : 0;
	if (dyn[0] & (1 << DT_HASH))
		p->hashtab = laddr(p, dyn[DT_HASH]);
	if (dyn[0] & (1 << DT_SONAME))
		p->soname = ver_str(p, dyn[DT_SONAME]);
	if (dyn[0] & (1 << DT_RPATH))
		p->rpath_orig = p->strings + dyn[DT_RPATH];
	if (dyn[0] & (1 << DT_RUNPATH)) {
		p->rpath_orig = p->strings + dyn[DT_RUNPATH];
		p->has_runpath = 1;
	}
	if (dyn[0] & (1 << DT_PLTGOT))
		p->got = laddr(p, dyn[DT_PLTGOT]);
	p->flags = (dyn[0] & (1 << DT_FLAGS)) ? dyn[DT_FLAGS] : 0;
	p->flags1 = 0;
	search_vec(p->dynv, &p->flags1, DT_FLAGS_1);
	if (p->flags1 & DF_1_INTERPOSE)
		p->is_interpose = 1;
	size_t aud_val = 0;
	if (search_vec(p->dynv, &aud_val, DT_AUDIT))
		p->dt_audit = ver_str(p, aud_val);
	if (search_vec(p->dynv, &aud_val, DT_DEPAUDIT))
		p->dt_depaudit = ver_str(p, aud_val);
	if (search_vec(p->dynv, dyn, DT_GNU_HASH))
		p->ghashtab = laddr(p, *dyn);
	if (search_vec(p->dynv, dyn, DT_VERSYM))
		p->versym = laddr(p, *dyn);
	if (search_vec(p->dynv, dyn, DT_VERDEF))
		p->verdef = laddr(p, *dyn);
	if (search_vec(p->dynv, dyn, DT_VERDEFNUM)) {
		p->verdefnum = *dyn;
		p->has_verdefnum = 1;
	}
	if (search_vec(p->dynv, dyn, DT_VERNEED))
		p->verneed = laddr(p, *dyn);
	if (search_vec(p->dynv, dyn, DT_VERNEEDNUM)) {
		p->verneednum = *dyn;
		p->has_verneednum = 1;
	}
}

hidden void __dl_decode_dyn(struct dso *p)
{
	decode_dyn_local(p);
}

static void *dl_mmap(size_t n)
{
	void *p;
	int prot = PROT_READ | PROT_WRITE, flags = MAP_ANONYMOUS | MAP_PRIVATE;
#ifdef SYS_mmap2
	p = (void *)__syscall(SYS_mmap2, 0, n, prot, flags, -1, 0);
#else
	p = (void *)__syscall(SYS_mmap, 0, n, prot, flags, -1, 0);
#endif
	return (unsigned long)p > -4096UL ? 0 : p;
}

static void makefuncdescs_local(struct dso *p)
{
	static int self_done;
	size_t nsym = count_syms(p);
	size_t i, size = nsym * sizeof(*p->funcdescs);

	if (!self_done) {
		p->funcdescs = dl_mmap(size);
		self_done = 1;
	} else {
		p->funcdescs = malloc(size);
	}
	if (!p->funcdescs) {
		if (!__dl_runtime) a_crash();
		dl_error_local("Error allocating function descriptors for %s", p->name);
		longjmp(*__dl_rtld_fail, 1);
	}
	for (i = 0; i < nsym; i++) {
		if ((p->syms[i].st_info & 0xf) == STT_FUNC && p->syms[i].st_shndx) {
			p->funcdescs[i].addr = laddr(p, p->syms[i].st_value);
			p->funcdescs[i].got = p->got;
		} else {
			p->funcdescs[i].addr = 0;
			p->funcdescs[i].got = 0;
		}
	}
}

hidden void __dl_makefuncdescs(struct dso *p)
{
	makefuncdescs_local(p);
}

/* Core two-pass relocation processor:
 *   - Pass 1 resolves standard data, GOT, PLT, TLS, and COPY relocations while
 *     recording whether any IRELATIVE / STT_GNU_IFUNC relocations exist.
 *   - Pass 2 executes IFUNC resolvers after all Pass-1 data/GOT relocations and
 *     initial TLS images are in place so resolver functions can safely read
 *     relocated globals, __hwcap, and thread-local storage. */
static void do_relocs(struct dso *dso, size_t *rel, size_t rel_size, size_t stride, int pass, int *has_ifunc)
{
	unsigned char *base = dso->base;
	Sym *syms = dso->syms;
	char *strings = dso->strings;
	Sym *sym;
	const char *name;
	int type;
	int sym_index;
	struct symdef def;
	size_t *reloc_addr;
	size_t sym_val;
	size_t tls_val;
	size_t addend;
	int skip_relative = 0, reuse_addends = 0, save_slot = 0;

	if (dso == &__dl_ldso) {
		if (rel == apply_addends_to)
			reuse_addends = 1;
		skip_relative = 1;
	}

	for (; rel_size; rel += stride, rel_size -= stride * sizeof(size_t)) {
		if (skip_relative && IS_RELATIVE(rel[1], dso->syms)) continue;
		type = R_TYPE(rel[1]);
		if (type == REL_NONE) continue;
		reloc_addr = laddr(dso, rel[0]);

		if (stride > 2) {
			addend = rel[2];
		} else if (type == REL_GOT || type == REL_PLT || type == REL_COPY) {
			addend = 0;
		} else if (reuse_addends) {
			/* Save inline DT_REL addends during Stage 2 self-relocation
			 * (__dl_ns[0].head == &__dl_ldso) before clobbering *reloc_addr,
			 * then replay them during Stage 3 final relocation. */
			if (__dl_ns[0].head == &__dl_ldso)
				saved_addends[save_slot] = *reloc_addr;
			addend = saved_addends[save_slot++];
		} else {
			addend = *reloc_addr;
		}

		if (type == REL_IRELATIVE || type == REL_JMP_IREL) {
			if (pass == 1) {
				if (has_ifunc) *has_ifunc = 1;
				continue;
			}
			if (__dl_ldd_mode) continue;
			void *impl = __call_ifunc_resolver((uintptr_t)laddr(dso, addend));
			if (!impl) {
				dl_error_local("Error relocating %s: IRELATIVE resolver returned NULL",
					dso->name);
				if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
				continue;
			}
#if defined(__powerpc64__) && (!defined(_CALL_ELF) || _CALL_ELF < 2)
			if (type == REL_JMP_IREL) {
				reloc_addr[0] = ((size_t *)impl)[0];
				reloc_addr[1] = ((size_t *)impl)[1];
				continue;
			}
#endif
			*reloc_addr = (size_t)impl;
			continue;
		}

		sym_index = R_SYM(rel[1]);
		if (sym_index) {
			struct symver_req req = { .mode = SYMVER_UNVER };
			sym = syms + sym_index;
			name = strings + sym->st_name;
			if (stage3_ready)
				DL_DBG(D_SYMBOLS, "symbol=%s; lookup in scope of %s", name, dso->name);
			if (dso->versym) {
				uint16_t raw = dso->versym[sym_index];
				uint16_t ndx = raw & VERSYM_VERSION;
				if (ndx >= VER_NDX_BASE && ndx < VER_NDX_LORESERVE &&
				    ndx < dso->nverinfo && dso->verinfo && dso->verinfo[ndx].name) {
					req.mode = SYMVER_EXACT;
					req.name = dso->verinfo[ndx].name;
					req.hash = dso->verinfo[ndx].hash;
					req.is_hidden = (raw & VERSYM_HIDDEN) != 0;
				}
			}
			if ((sym->st_info >> 4) == STB_LOCAL) {
				def = (struct symdef){ .dso = dso, .sym = sym };
			} else if (type == REL_COPY) {
				def = find_sym_ns_skip(dso->nsid, dso, name, 0, &req);
			} else if (dso->deep_scope) {
				def = find_sym_ver_local(dso->deep_scope, name, type == REL_PLT, 1, &req);
				if (!def.sym)
					def = find_sym_ns_local(dso->nsid, name, type == REL_PLT, &req);
			} else {
				def = find_sym_ns_local(dso->nsid, name, type == REL_PLT, &req);
			}
			if (stage3_ready) {
				if (!def.sym)
					def = __dl_resolve_compat_sym(dso, name, &req);
#ifdef __i386__
				if (def.sym && def.dso == &__dl_ldso && req.mode == SYMVER_EXACT)
					def = __dl_remap_i386_abi32(name, def);
#endif
			}
			if (!def.sym && (sym->st_shndx != SHN_UNDEF
			    || sym->st_info >> 4 != STB_WEAK)) {
				if (pass == 2) continue;
				if (dso->lazy && (type == REL_PLT || type == REL_GOT)) {
					dso->lazy[3 * dso->lazy_cnt + 0] = rel[0];
					dso->lazy[3 * dso->lazy_cnt + 1] = rel[1];
					dso->lazy[3 * dso->lazy_cnt + 2] = addend;
					dso->lazy_cnt++;
					continue;
				}
				dl_error_local("Error relocating %s: %s: symbol not found",
					dso->name, name);
				if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
				continue;
			}
		} else {
			if (pass == 2) continue;
			sym = 0;
			def.sym = 0;
			def.dso = dso;
		}

		int is_ifunc = def.sym && def.sym->st_shndx != SHN_UNDEF
			&& (def.sym->st_info & 0xf) == STT_GNU_IFUNC;
		if (pass == 1) {
			if (is_ifunc) {
				if (has_ifunc) *has_ifunc = 1;
				continue;
			}
		} else {
			if (!is_ifunc) continue;
			if (def.dso != dso && def.dso != &__dl_ldso && !def.dso->relocated) {
				dl_error_local("Error relocating %s: %s: IFUNC defined in unrelocated object %s",
					dso->name, name, def.dso->name);
				if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
				continue;
			}
			if (__dl_ldd_mode) continue;
			void *impl = __call_ifunc_resolver(
				(uintptr_t)laddr(def.dso, def.sym->st_value));
			if (!impl) {
				dl_error_local("Error relocating %s: %s: IFUNC resolver returned NULL",
					dso->name, name);
				if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
				continue;
			}
			if (stage3_ready)
				DL_DBG(D_RELOC, "IFUNC resolve %s in %s -> %p", name, dso->name, impl);
			sym_val = (size_t)impl;
			if (stage3_ready && sym_index && def.sym && def.dso && __dl_nauditors)
				sym_val = __dl_audit_symbind(dso, def.dso, def.sym, sym_val, name, 0);
			tls_val = 0;
			goto apply_reloc;
		}

		sym_val = def.sym ? (size_t)laddr(def.dso, def.sym->st_value) : 0;
		tls_val = def.sym ? def.sym->st_value : 0;
		if (__dl_runtime && sym_index && def.sym && def.dso && def.dso != dso)
			__dl_add_sym_dep(dso, def.dso);
		if (stage3_ready && sym_index && def.sym && def.dso && __dl_nauditors
		    && type != REL_DTPMOD && type != REL_DTPOFF
		    && type != REL_TPOFF && type != REL_TPOFF_NEG
		    && type != REL_TLSDESC)
			sym_val = __dl_audit_symbind(dso, def.dso, def.sym, sym_val, name, 0);
		if (stage3_ready && def.sym && sym_index) {
			DL_DBG(D_BINDINGS, "binding file %s to %s: symbol `%s' (%p)",
				dso->name, def.dso->name, name, (void *)sym_val);
		}

		if ((type == REL_TPOFF || type == REL_TPOFF_NEG)
		    && (def.sym || !sym_index) && !def.dso->static_tls) {
			dl_error_local("Error relocating %s: %s: initial-exec TLS "
				"resolves to dynamic definition in %s",
				dso->name, sym ? name : "(local)", def.dso->name);
			if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
			continue;
		}

apply_reloc:
		switch (type) {
		case REL_OFFSET:
			addend -= (size_t)reloc_addr;
			/* fallthrough */
		case REL_SYMBOLIC:
		case REL_GOT:
		case REL_PLT:
			*reloc_addr = sym_val + addend;
			break;
		case REL_USYMBOLIC:
			memcpy(reloc_addr, &(size_t){ sym_val + addend }, sizeof(size_t));
			break;
		case REL_RELATIVE:
			*reloc_addr = (size_t)base + addend;
			break;
		case REL_SYM_OR_REL:
			if (sym) *reloc_addr = sym_val + addend;
			else *reloc_addr = (size_t)base + addend;
			break;
		case REL_COPY:
			memcpy(reloc_addr, (void *)sym_val, sym->st_size);
			break;
		case REL_OFFSET32:
			*(uint32_t *)reloc_addr = sym_val + addend - (size_t)reloc_addr;
			break;
		case REL_FUNCDESC:
			*reloc_addr = def.sym ? (size_t)(def.dso->funcdescs
				+ (def.sym - def.dso->syms)) : 0;
			break;
		case REL_FUNCDESC_VAL:
			if ((sym->st_info & 0xf) == STT_SECTION) *reloc_addr += sym_val;
			else *reloc_addr = sym_val;
			reloc_addr[1] = def.sym ? (size_t)def.dso->got : 0;
			break;
		case REL_DTPMOD:
			*reloc_addr = def.dso->tls_id;
			break;
		case REL_DTPOFF:
			*reloc_addr = tls_val + addend - DTP_OFFSET;
			break;
#ifdef TLS_ABOVE_TP
		case REL_TPOFF:
			*reloc_addr = tls_val + def.dso->tls.offset + TPOFF_K + addend;
			break;
#else
		case REL_TPOFF:
			*reloc_addr = tls_val - def.dso->tls.offset + addend;
			break;
		case REL_TPOFF_NEG:
			*reloc_addr = def.dso->tls.offset - tls_val + addend;
			break;
#endif
		case REL_TLSDESC:
			if (stride < 3) addend = reloc_addr[!TLSDESC_BACKWARDS];
			if (sym_index && !def.sym) {
				reloc_addr[0] = (size_t)__tlsdesc_static;
				reloc_addr[1] = addend;
			} else if (!def.dso->static_tls) {
				struct td_index *new = malloc(sizeof *new);
				if (!new) {
					dl_error_local(
						"Error relocating %s: cannot allocate TLSDESC for %s",
						dso->name, sym ? name : "(local)");
					longjmp(*__dl_rtld_fail, 1);
				}
				new->next = dso->td_index;
				dso->td_index = new;
				new->args[0] = def.dso->tls_id;
				new->args[1] = tls_val + addend - DTP_OFFSET;
				reloc_addr[0] = (size_t)__tlsdesc_dynamic;
				reloc_addr[1] = (size_t)new;
			} else {
				reloc_addr[0] = (size_t)__tlsdesc_static;
#ifdef TLS_ABOVE_TP
				reloc_addr[1] = tls_val + def.dso->tls.offset
					+ TPOFF_K + addend;
#else
				reloc_addr[1] = tls_val - def.dso->tls.offset + addend;
#endif
			}
			if (TLSDESC_BACKWARDS) {
				size_t tmp = reloc_addr[0];
				reloc_addr[0] = reloc_addr[1];
				reloc_addr[1] = tmp;
			}
			break;
		default:
			dl_error_local("Error relocating %s: unsupported relocation type %d",
				dso->name, type);
			if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
			continue;
		}
	}
}

static void do_relr_relocs(struct dso *dso, size_t *relr, size_t relr_size)
{
	if (dso == &__dl_ldso) return; /* Self-relocation was completed in _dlstart_c. */
	unsigned char *base = dso->base;
	size_t *reloc_addr = 0;
	for (; relr_size; relr++, relr_size -= sizeof(size_t)) {
		if ((relr[0] & 1) == 0) {
			reloc_addr = laddr(dso, relr[0]);
			*reloc_addr++ += (size_t)base;
		} else {
			int i = 0;
			for (size_t bitmap = relr[0]; (bitmap >>= 1); i++)
				if (bitmap & 1)
					reloc_addr[i] += (size_t)base;
			reloc_addr += 8 * sizeof(size_t) - 1;
		}
	}
}

static void do_mips_relocs(struct dso *p, size_t *got, int pass, int *has_ifunc)
{
	size_t i, j, rel[2];
	unsigned char *base = p->base;
	i = 0; search_vec(p->dynv, &i, DT_MIPS_LOCAL_GOTNO);
	if (p == &__dl_ldso) {
		got += i;
	} else if (pass == 1) {
		while (i--) *got++ += (size_t)base;
	} else {
		got += i;
	}
	j = 0; search_vec(p->dynv, &j, DT_MIPS_GOTSYM);
	i = 0; search_vec(p->dynv, &i, DT_MIPS_SYMTABNO);
	Sym *sym = p->syms + j;
	rel[0] = (unsigned char *)got - base;
	for (i -= j; i; i--, sym++, rel[0] += sizeof(size_t)) {
		rel[1] = R_INFO(sym - p->syms, R_MIPS_JUMP_SLOT);
		do_relocs(p, rel, sizeof rel, 2, pass, has_ifunc);
	}
}

hidden void __dl_redo_lazy_relocs(void)
{
	struct dso *p = __dl_lazy_head, *next;
	__dl_lazy_head = 0;
	for (; p; p = next) {
		next = p->lazy_next;
		size_t size = p->lazy_cnt * 3 * sizeof(size_t);
		size_t stack_buf[256];
		size_t *copy = size <= sizeof stack_buf ? stack_buf : malloc(size);
		int has_ifunc = 0;
		if (copy) memcpy(copy, p->lazy, size);
		p->lazy_cnt = 0;
		do_relocs(p, p->lazy, size, 3, 1, &has_ifunc);
		if (has_ifunc) {
			if (copy) do_relocs(p, copy, size, 3, 2, 0);
			else if (!p->lazy_cnt) do_relocs(p, p->lazy, size, 3, 2, 0);
		}
		if (copy && copy != stack_buf) free(copy);
		if (p->lazy_cnt) {
			p->lazy_next = __dl_lazy_head;
			__dl_lazy_head = p;
		} else {
			free(p->lazy);
			p->lazy = 0;
			p->lazy_next = 0;
		}
	}
}

static void refresh_static_tls(struct dso *p)
{
	if (!__dl_initial_tls_ready) return;
	if ((!__dl_runtime || p->static_tls) && p->tls.size)
		init_tls_slot(static_tls_slot(__pthread_self(), p), &p->tls);
}

/* Relocate pointer-valued entries inside writable PT_DYNAMIC arrays in-place
 * before PT_GNU_RELRO mprotect() marks .dynamic read-only, matching the
 * relocated-DT_STRTAB/DT_SYMTAB ABI expected by sanitizers and debuggers. */
static void adjust_dyn_ptrs(struct dso *p)
{
	size_t i, dynv_vaddr;
	int writable = 0;

	if (DL_FDPIC || !p || p->dyn_adjusted || !p->base || !p->dynv || !p->phdr || p->phnum <= 0)
		return;

	dynv_vaddr = (size_t)((unsigned char *)p->dynv - p->base);
	for (i = 0; i < (size_t)p->phnum; i++) {
		Phdr *ph = (Phdr *)((char *)p->phdr + i * p->phentsize);
		if (ph->p_type == PT_LOAD && (ph->p_flags & PF_W) &&
		    dynv_vaddr >= ph->p_vaddr && ph->p_memsz >= sizeof(size_t) * 2 &&
		    dynv_vaddr - ph->p_vaddr <= ph->p_memsz - sizeof(size_t) * 2) {
			writable = 1;
			break;
		}
	}
	if (!writable) {
		p->dyn_adjusted = 1;
		return;
	}

	for (i = 0; p->dynv[i]; i += 2) {
		switch (p->dynv[i]) {
		case DT_HASH:
		case DT_PLTGOT:
		case DT_STRTAB:
		case DT_SYMTAB:
		case DT_JMPREL:
		case DT_VERSYM:
		case DT_GNU_HASH:
#ifdef DT_RELR
		case DT_RELR:
#endif
			p->dynv[i + 1] += (size_t)p->base;
			break;
		case DT_RELA:
		case DT_REL:
			if (p->dynv[i + 1] != 0)
				p->dynv[i + 1] += (size_t)p->base;
			break;
		}
	}
	p->dyn_adjusted = 1;
}

static void reloc_one_local(struct dso *p)
{
	size_t dyn[DYN_CNT];
	int has_ifunc = 0;

	if (p->relocated || p->mark) return;
	p->mark = 1;
	if (stage3_ready)
		DL_DBG(D_RELOC, "relocation processing: %s", p->name);

	/* Defer &__dl_ldso during dependency walks so shared sanitizer runtimes
	 * and preload libraries finish relocating before libc.so re-binds its own
	 * global/PLT slots in Stage 3. */
	if (__dl_ns[0].head != &__dl_ldso && p->deps) {
		for (size_t i = 0; p->deps[i]; i++) {
			if (p->deps[i] == &__dl_ldso) continue;
			reloc_one_local(p->deps[i]);
		}
	}

	decode_vec(p->dynv, dyn, DYN_CNT);
	if (NEED_MIPS_GOT_RELOCS)
		do_mips_relocs(p, laddr(p, dyn[DT_PLTGOT]), 1, &has_ifunc);
	do_relocs(p, laddr(p, dyn[DT_JMPREL]), dyn[DT_PLTRELSZ],
		2 + (dyn[DT_PLTREL] == DT_RELA), 1, &has_ifunc);
	do_relocs(p, laddr(p, dyn[DT_REL]), dyn[DT_RELSZ], 2, 1, &has_ifunc);
	do_relocs(p, laddr(p, dyn[DT_RELA]), dyn[DT_RELASZ], 3, 1, &has_ifunc);
	if (!DL_FDPIC)
		do_relr_relocs(p, laddr(p, dyn[DT_RELR]), dyn[DT_RELRSZ]);

	if (__dl_ns[0].head != &__dl_ldso) {
		if (!__dl_runtime || has_ifunc)
			refresh_static_tls(p);
		if (has_ifunc) {
			if (NEED_MIPS_GOT_RELOCS)
				do_mips_relocs(p, laddr(p, dyn[DT_PLTGOT]), 2, 0);
			do_relocs(p, laddr(p, dyn[DT_JMPREL]), dyn[DT_PLTRELSZ],
				2 + (dyn[DT_PLTREL] == DT_RELA), 2, 0);
			do_relocs(p, laddr(p, dyn[DT_REL]), dyn[DT_RELSZ], 2, 2, 0);
			do_relocs(p, laddr(p, dyn[DT_RELA]), dyn[DT_RELASZ], 3, 2, 0);
			refresh_static_tls(p);
		}
		adjust_dyn_ptrs(p);
		if (p->relro_start != p->relro_end) {
			long ret = __syscall(SYS_mprotect, laddr(p, p->relro_start),
				p->relro_end - p->relro_start, PROT_READ);
			if (ret != 0 && ret != -ENOSYS) {
				__dl_set_errno((int)-ret);
				dl_error_local("Error relocating %s: RELRO protection failed: %m",
					p->name);
				if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
			}
		}
	}

	p->mark = 0;
	p->relocated = 1;
}

static void reloc_all_local(struct dso *p)
{
	for (; p; p = p->next) {
		if (p == &__dl_ldso && __dl_ns[0].head != &__dl_ldso) continue;
		reloc_one_local(p);
	}
}

hidden void __dl_reloc_one(struct dso *p)
{
	reloc_one_local(p);
}

hidden void __dl_reloc_all(struct dso *p)
{
	reloc_all_local(p);
}

static void kernel_mapped_dso(struct dso *p)
{
	size_t min_addr = -1, max_addr = 0, cnt;
	Phdr *ph = p->phdr;
	for (cnt = p->phnum; cnt--; ph = (void *)((char *)ph + p->phentsize)) {
		if (ph->p_type == PT_DYNAMIC) {
			p->dynv = laddr(p, ph->p_vaddr);
		} else if (ph->p_type == PT_GNU_RELRO) {
			p->relro_start = ph->p_vaddr & -PAGE_SIZE;
			p->relro_end = (ph->p_vaddr + ph->p_memsz) & -PAGE_SIZE;
		} else if (ph->p_type == PT_GNU_STACK) {
			if (!__dl_runtime && ph->p_memsz > __default_stacksize) {
				__default_stacksize =
					ph->p_memsz < DEFAULT_STACK_MAX ?
					ph->p_memsz : DEFAULT_STACK_MAX;
			}
		}
		if (ph->p_type != PT_LOAD) continue;
		if (ph->p_vaddr < min_addr)
			min_addr = ph->p_vaddr;
		if (ph->p_vaddr + ph->p_memsz > max_addr)
			max_addr = ph->p_vaddr + ph->p_memsz;
	}
	min_addr &= -PAGE_SIZE;
	max_addr = (max_addr + PAGE_SIZE - 1) & -PAGE_SIZE;
	p->map = p->base + min_addr;
	p->map_len = max_addr - min_addr;
	p->kernel_mapped = 1;
}

void __libc_exit_fini(void)
{
	struct dso *p;
	size_t dyn[DYN_CNT];
	pthread_t self = __pthread_self();

	/* Acquire both locks in dlopen lock order before setting __dl_shutting_down
	 * so holding either lock suffices to observe shutdown state safely. */
	pthread_rwlock_wrlock(&__dl_lock);
	pthread_mutex_lock(&__dl_init_fini_lock);
	__dl_shutting_down = 1;
	pthread_rwlock_unlock(&__dl_lock);
	while ((p = __dl_fini_head)) {
		__dl_fini_head = p->fini_next;
		p->fini_next = 0;
		while (p->ctor_visitor && p->ctor_visitor != self)
			pthread_cond_wait(&__dl_ctor_cond, &__dl_init_fini_lock);
		if (!p->constructed) continue;
		p->constructed = 0;
		p->ctor_visitor = self;
		decode_vec(p->dynv, dyn, DYN_CNT);
		DL_DBG(D_FILES, "calling fini: %s", p->name);
		pthread_mutex_unlock(&__dl_init_fini_lock);
		if (dyn[0] & (1 << DT_FINI_ARRAY)) {
			size_t n = dyn[DT_FINI_ARRAYSZ] / sizeof(size_t);
			size_t *fn = (size_t *)laddr(p, dyn[DT_FINI_ARRAY]) + n;
			while (n--) ((void (*)(void))*--fn)();
		}
#ifndef NO_LEGACY_INITFINI
		if ((dyn[0] & (1 << DT_FINI)) && dyn[DT_FINI])
			fpaddr(p, dyn[DT_FINI])();
#endif
		pthread_mutex_lock(&__dl_init_fini_lock);
		p->ctor_visitor = 0;
		pthread_cond_broadcast(&__dl_ctor_cond);
	}
	pthread_mutex_unlock(&__dl_init_fini_lock);
	if (__dl_nauditors > 0) {
		for (int ns = 0; ns < DL_NS_MAX; ns++) {
			if (!__dl_ns[ns].active || __dl_ns[ns].reserved || !__dl_ns[ns].head)
				continue;
			__dl_audit_activity(ns, LA_ACT_DELETE);
			for (struct dso *q = __dl_ns[ns].head; q; q = q->next)
				__dl_audit_objclose_dso(q);
			__dl_audit_activity(ns, LA_ACT_CONSISTENT);
		}
	}
}

void __ldso_atfork(int who)
{
	if (who < 0) {
		pthread_rwlock_wrlock(&__dl_lock);
		pthread_mutex_lock(&__dl_init_fini_lock);
	} else {
		pthread_mutex_unlock(&__dl_init_fini_lock);
		pthread_rwlock_unlock(&__dl_lock);
	}
}

hidden struct dso **__dl_queue_ctors(struct dso *dso)
{
	size_t cnt, qpos, spos, i;
	struct dso *p, **queue, **stack;

	if (__dl_ldd_mode) return 0;

	if (dso->bfs_built) {
		for (cnt = 0; dso->deps[cnt]; cnt++)
			dso->deps[cnt]->mark = 0;
		cnt++;
	} else {
		for (cnt = 0, p = __dl_ns[dso->nsid].head; p; cnt++, p = p->next)
			p->mark = 0;
		__dl_ldso.mark = 0;
	}
	cnt++;
	if (dso == __dl_app_dso && cnt <= countof(builtin_ctor_queue))
		queue = builtin_ctor_queue;
	else
		queue = calloc(cnt, sizeof *queue);

	if (!queue) {
		__dl_error("Error allocating constructor queue: %m\n");
		if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
		return 0;
	}

	/* Use opposite ends of the buffer as an output queue and DFS work stack. */
	stack = queue;
	qpos = 0;
	spos = cnt;
	stack[--spos] = dso;
	dso->next_dep = 0;
	dso->mark = 1;

	while (spos < cnt) {
		p = stack[spos++];
		while (p->next_dep < p->ndeps_direct) {
			if (p->deps[p->next_dep]->mark) {
				p->next_dep++;
			} else {
				stack[--spos] = p;
				p = p->deps[p->next_dep];
				p->next_dep = 0;
				p->mark = 1;
			}
		}
		queue[qpos++] = p;
	}
	queue[qpos] = 0;
	for (i = 0; i < qpos; i++) queue[i]->mark = 0;

	/* Stable partition: DF_1_INITFIRST objects construct ahead of normal ones. */
	size_t ins = 0;
	for (i = 0; i < qpos; i++) {
		if (queue[i]->flags1 & DF_1_INITFIRST) {
			if (i != ins) {
				struct dso *tmp = queue[i];
				memmove(queue + ins + 1, queue + ins, (i - ins) * sizeof *queue);
				queue[ins] = tmp;
			}
			ins++;
		}
	}
	for (i = 0; i < qpos; i++) {
		if (queue[i]->ctor_visitor && queue[i]->ctor_visitor->tid < 0) {
			__dl_error("State of %s is inconsistent due to multithreaded fork\n",
				queue[i]->name);
			free(queue);
			if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
		}
	}

	return queue;
}

hidden void __dl_do_init_fini(struct dso **queue)
{
	struct dso *p;
	size_t dyn[DYN_CNT], i;
	pthread_t self = __pthread_self();

	if (!queue) return;

	pthread_mutex_lock(&__dl_init_fini_lock);
	for (i = 0; (p = queue[i]); i++) {
		while ((p->ctor_visitor && p->ctor_visitor != self) || __dl_shutting_down)
			pthread_cond_wait(&__dl_ctor_cond, &__dl_init_fini_lock);
		if (p->ctor_visitor || p->constructed)
			continue;
		p->ctor_visitor = self;

		decode_vec(p->dynv, dyn, DYN_CNT);
		if (dyn[0] & ((1 << DT_FINI) | (1 << DT_FINI_ARRAY))) {
			p->fini_next = __dl_fini_head;
			__dl_fini_head = p;
		}

		pthread_mutex_unlock(&__dl_init_fini_lock);

		/* Skip the main executable's DT_INIT / DT_INIT_ARRAY only when an
		 * older CSU wrapper (__libc_csu_init, distinct from raw DT_INIT) was
		 * passed to __libc_start_main and will invoke them itself. */
		if (!(p == __dl_app_dso && libc.app_has_init)) {
#ifndef NO_LEGACY_INITFINI
			if ((dyn[0] & (1 << DT_INIT)) && dyn[DT_INIT]) {
				DL_DBG(D_FILES, "calling init: %s", p->name);
				((void (*)(int, char **, char **))fpaddr(p, dyn[DT_INIT]))(
					dls_argc, dls_argv, __environ);
			}
#endif
			if (dyn[0] & (1 << DT_INIT_ARRAY)) {
				size_t n = dyn[DT_INIT_ARRAYSZ] / sizeof(size_t);
				if (n) DL_DBG(D_FILES, "calling init_array (%zu): %s", n, p->name);
				size_t *fn = laddr(p, dyn[DT_INIT_ARRAY]);
				while (n--)
					((void (*)(int, char **, char **))*fn++)(
						dls_argc, dls_argv, __environ);
			}
		}

		pthread_mutex_lock(&__dl_init_fini_lock);
		p->ctor_visitor = 0;
		p->constructed = 1;
		pthread_cond_broadcast(&__dl_ctor_cond);
	}
	pthread_mutex_unlock(&__dl_init_fini_lock);
}

void __libc_start_init(void)
{
	if (!dls_preinit_done && __dl_app_dso) {
		dls_preinit_done = 1;
		size_t pre_v = 0, pre_sz = 0;
		if (search_vec(__dl_app_dso->dynv, &pre_v, DT_PREINIT_ARRAY)
		    && search_vec(__dl_app_dso->dynv, &pre_sz, DT_PREINIT_ARRAYSZ) && pre_sz) {
			size_t n = pre_sz / sizeof(size_t);
			size_t *fn = laddr(__dl_app_dso, pre_v);
			while (n--)
				((void (*)(int, char **, char **))*fn++)(
					dls_argc, dls_argv, __environ);
		}
	}
	if (main_ctor_queue) {
		__dl_do_init_fini(main_ctor_queue);
		if (!__malloc_replaced && main_ctor_queue != builtin_ctor_queue)
			free(main_ctor_queue);
		main_ctor_queue = 0;
	}
}

static void dl_debug_state(void)
{
}
weak_alias(dl_debug_state, _dl_debug_state);

void __init_tls(size_t *auxv)
{
	(void)auxv;
}

void __init_iplt(size_t *auxv)
{
	(void)auxv;
}

hidden void __dl_update_tls_size(void)
{
	size_t total_tls = __dl_tls_offset > __dl_static_tls_limit
		? __dl_tls_offset : __dl_static_tls_limit;
	libc.tls_cnt = __dl_tls_cnt;
	libc.tls_align = __dl_tls_align;
	libc.tls_size = ALIGN(
		(1 + __dl_tls_cnt) * sizeof(void *) +
		total_tls +
		sizeof(struct pthread) +
		__rseq_tail +
		__dl_tls_align * 2,
		__dl_tls_align);
}

hidden void __dl_install_new_tls(uintptr_t *newdtv_slab)
{
	sigset_t set;
	pthread_t self = __pthread_self(), td;
	size_t i, old_cnt = __dl_dtv_installed_cnt;

	__block_app_sigs(&set);
	__tl_lock();
	for (i = 0, td = self; !i || td != self; i++, td = td->next) {
		size_t cur_cnt = td->dtv ? (size_t)td->dtv[0] : 0;
		uintptr_t *dtv = td->dtv;
		if (newdtv_slab && cur_cnt < __dl_tls_cnt) {
			dtv = newdtv_slab + i * (__dl_tls_cnt + 1);
			if (td->dtv)
				memcpy(dtv, td->dtv, (cur_cnt + 1) * sizeof(uintptr_t));
			dtv[0] = __dl_tls_cnt;
		}
		for (struct tls_slot *s = __dl_tls_slots_head; s; s = s->next) {
			if (!s->in_use || !s->owner || !dtv || dtv[s->id]) continue;
			struct dso *owner = s->owner;
			if (owner->static_tls) {
				unsigned char *slot = static_tls_slot(td, owner);
				init_tls_slot(slot, &owner->tls);
				dtv[s->id] = (uintptr_t)slot + DTP_OFFSET;
			} else if (owner->tls_runtime_buf) {
				size_t stride = owner->tls.size + owner->tls.align;
				unsigned char *mem = owner->tls_runtime_buf + i * stride;
				unsigned char *aligned = mem + (((uintptr_t)owner->tls.image - (uintptr_t)mem) & (owner->tls.align - 1));
				init_tls_slot(aligned, &owner->tls);
				dtv[s->id] = (uintptr_t)aligned + DTP_OFFSET;
			}
		}
	}

	/* Ensure initialized TLS data and DTV entries are globally visible across
	 * cores before publishing enlarged DTV pointers to running threads. */
	__membarrier_signal_locked();

	if (newdtv_slab) {
		for (i = 0, td = self; !i || td != self; i++, td = td->next) {
			if (!td->dtv || (size_t)td->dtv[0] < __dl_tls_cnt)
				td->dtv = newdtv_slab + i * (__dl_tls_cnt + 1);
		}
		__dl_dtv_installed_cnt = __dl_tls_cnt;
	}

	__tl_unlock();
	__restore_sigs(&set);
	DL_DBG(D_TLS, "installed DTV update: old_cnt=%zu new_cnt=%zu", old_cnt, __dl_tls_cnt);
}

/* =========================================================================
 * Dynamic Linker Bootstrap Pipeline (Stages 2 -> 2b -> 3)
 *
 * Stage 1 (_dlstart_c in dlstart.c) applied relative relocations to libc.so.
 * Stage 2 (__dls2) performs Pass-1 symbolic relocations on libc.so itself
 *   using only local helpers (stage3_ready == 0, err_ready == 0, no TLS).
 * Stage 2b (__dls2b) installs the initial builtin thread pointer; it is
 *   reached via dynamic symbol lookup so the compiler cannot hoist TCB or
 *   &errno reads across Stage 2's self-relocation.
 * Stage 3 (__dls3) runs with libc.so fully relocated and TLS active; it maps
 *   the main program and dependencies, sets up final TLS + rseq + ssp, runs
 *   two-pass relocations (app before ldso for COPY and sanitizer ordering),
 *   and jumps to AT_ENTRY.
 *
 * ABI NOTE: __dls2b and __dls3 MUST keep default symbol visibility so
 * find_sym_local(&__dl_ldso, ...) can locate them in .dynsym.
 * ========================================================================= */

hidden void __dls2(unsigned char *base, size_t *sp)
{
	size_t *auxv;
	for (auxv = sp + 1 + *sp + 1; *auxv; auxv++);
	auxv++;
	if (DL_FDPIC) {
		void *p1 = (void *)sp[-2];
		void *p2 = (void *)sp[-1];
		if (!p1) {
			size_t aux[AUX_CNT];
			decode_vec(auxv, aux, AUX_CNT);
			if (aux[AT_BASE]) __dl_ldso.base = (void *)aux[AT_BASE];
			else __dl_ldso.base = (void *)(aux[AT_PHDR] & -4096);
		}
		app_loadmap = p2 ? p1 : 0;
		__dl_ldso.loadmap = p2 ? p2 : p1;
		__dl_ldso.base = laddr(&__dl_ldso, 0);
	} else {
		__dl_ldso.base = base;
	}
	Ehdr *ehdr = __ehdr_start ? (void *)__ehdr_start : (void *)__dl_ldso.base;
	__dl_ldso.name = __dl_ldso.shortname = "libc.so";
	__dl_ldso.phnum = ehdr->e_phnum;
	__dl_ldso.phdr = laddr(&__dl_ldso, ehdr->e_phoff);
	__dl_ldso.phentsize = ehdr->e_phentsize;
	search_vec(auxv, &__dl_page_size, AT_PAGESZ);
	kernel_mapped_dso(&__dl_ldso);
	decode_dyn_local(&__dl_ldso);

	if (DL_FDPIC) makefuncdescs_local(&__dl_ldso);

	/* Save inline DT_REL addends before Stage 2 overwrites *reloc_addr so
	 * Stage 3 can re-relocate &__dl_ldso cleanly against interposed symbols. */
	size_t dyn[DYN_CNT];
	decode_vec(__dl_ldso.dynv, dyn, DYN_CNT);
	size_t *rel = laddr(&__dl_ldso, dyn[DT_REL]);
	size_t rel_size = dyn[DT_RELSZ];
	size_t symbolic_rel_cnt = 0;
	apply_addends_to = rel;
	for (; rel_size; rel += 2, rel_size -= 2 * sizeof(size_t))
		if (!IS_RELATIVE(rel[1], __dl_ldso.syms)) symbolic_rel_cnt++;
	if (symbolic_rel_cnt >= ADDEND_LIMIT) a_crash();
	size_t addends[symbolic_rel_cnt + 1];
	saved_addends = addends;

	__dl_ns[0].head = &__dl_ldso;
	__dl_ns[0].syms_head = &__dl_ldso;
	reloc_all_local(&__dl_ldso);

	__dl_ldso.relocated = 0;

	struct symdef dls2b_def = find_sym_local(&__dl_ldso, "__dls2b", 0);
	if (DL_FDPIC) ((stage3_func)&__dl_ldso.funcdescs[dls2b_def.sym - __dl_ldso.syms])(sp, auxv);
	else ((stage3_func)laddr(&__dl_ldso, dls2b_def.sym->st_value))(sp, auxv);
}

void __dls2b(size_t *sp, size_t *auxv)
{
	search_vec(auxv, &__hwcap, AT_HWCAP);
	search_vec(auxv, &__hwcap2, AT_HWCAP2);
	search_vec(auxv, &__hwcap3, AT_HWCAP3);
	search_vec(auxv, &__hwcap4, AT_HWCAP4);
	libc.auxv = auxv;
	libc.tls_size = sizeof builtin_tls;
	libc.tls_align = __dl_tls_align;
	if (__init_tp(__copy_tls((void *)builtin_tls)) < 0)
		a_crash();

	struct symdef dls3_def = find_sym_local(&__dl_ldso, "__dls3", 0);
	if (DL_FDPIC) ((stage3_func)&__dl_ldso.funcdescs[dls3_def.sym - __dl_ldso.syms])(sp, auxv);
	else ((stage3_func)laddr(&__dl_ldso, dls3_def.sym->st_value))(sp, auxv);
}

void __dls3(size_t *sp, size_t *auxv)
{
	static struct dso app, vdso;
	size_t aux[AUX_CNT];
	size_t i;
	char *env_preload = 0;
	const char *env_audit = 0;
	char *replace_argv0 = 0;
	size_t vdso_base;
	int argc = *sp;
	char **argv = (void *)(sp + 1);
	char **argv_orig = argv;
	char **envp = argv + argc + 1;

	stage3_ready = 1;

	__environ = envp;
	decode_vec(auxv, aux, AUX_CNT);
	search_vec(auxv, &__sysinfo, AT_SYSINFO);
	__pthread_self()->sysinfo = __sysinfo;
	libc.page_size = aux[AT_PAGESZ];
	libc.secure = ((aux[0] & 0x7800) != 0x7800 || aux[AT_UID] != aux[AT_EUID]
		|| aux[AT_GID] != aux[AT_EGID] || aux[AT_SECURE]);

	if (!libc.secure) {
		__dl_env_path = getenv("LD_LIBRARY_PATH");
		env_preload = getenv("LD_PRELOAD");
		env_audit = getenv("LD_AUDIT");
		__dl_parse_ld_debug(getenv("LD_DEBUG"), getenv("LD_DEBUG_OUTPUT"));
	} else {
		__dl_scrub_secure_env(envp);
	}
	__dl_parse_tls_surplus();
	__init_ssp((void *)aux[AT_RANDOM]);

	const char *trace_env = getenv("LD_TRACE_LOADED_OBJECTS");
	if (trace_env && *trace_env) __dl_ldd_mode = 1;
	const char *bind_now_env = getenv("LD_BIND_NOW");
	if (bind_now_env && *bind_now_env) __dl_env_bind_now = 1;

	err_ready = 1;

	int kernel_mapped = (aux[AT_PHDR] != (size_t)__dl_ldso.phdr);
	int has_interp = 0;
	if (kernel_mapped) {
		size_t interp_off = 0;
		size_t tls_image = 0;
		Phdr *phdr = app.phdr = (void *)aux[AT_PHDR];
		app.phnum = aux[AT_PHNUM];
		app.phentsize = aux[AT_PHENT];
		for (i = aux[AT_PHNUM]; i; i--, phdr = (void *)((char *)phdr + aux[AT_PHENT])) {
			if (phdr->p_type == PT_PHDR)
				app.base = (void *)(aux[AT_PHDR] - phdr->p_vaddr);
			else if (phdr->p_type == PT_INTERP)
				interp_off = (size_t)phdr->p_vaddr;
			else if (phdr->p_type == PT_TLS) {
				tls_image = phdr->p_vaddr;
				app.tls.len = phdr->p_filesz;
				app.tls.size = phdr->p_memsz;
				app.tls.align = norm_tls_align(phdr->p_align);
			}
		}
		if (DL_FDPIC) app.loadmap = app_loadmap;
		if (app.tls.size) app.tls.image = laddr(&app, tls_image);
		if (interp_off) {
			__dl_ldso.name = laddr(&app, interp_off);
			has_interp = 1;
			if (__dl_ldd_mode)
				dprintf(1, "\t%s (%p)\n", __dl_ldso.name, __dl_ldso.base);
		}
		if ((aux[0] & (1UL << AT_EXECFN))
		    && strncmp((char *)aux[AT_EXECFN], "/proc/", 6))
			app.name = (char *)aux[AT_EXECFN];
		else
			app.name = argv[0];
		kernel_mapped_dso(&app);
	} else {
		int fd;
		char *ldname = argv[0];
		size_t l = strlen(ldname);
		if (l >= 3 && !strcmp(ldname + l - 3, "ldd")) __dl_ldd_mode = 1;
		argv++;
		while (argv[0] && argv[0][0] == '-' && argv[0][1] == '-') {
			char *opt = argv[0] + 2;
			*argv++ = (void *)-1;
			if (!*opt) {
				break;
			} else if (!memcmp(opt, "list", 5)) {
				__dl_ldd_mode = 1;
			} else if (!memcmp(opt, "library-path", 12)) {
				if (opt[12] == '=') __dl_env_path = opt + 13;
				else if (opt[12]) *argv = 0;
				else if (*argv) __dl_env_path = *argv++;
			} else if (!memcmp(opt, "preload", 7)) {
				if (opt[7] == '=') env_preload = opt + 8;
				else if (opt[7]) *argv = 0;
				else if (*argv) env_preload = *argv++;
			} else if (!memcmp(opt, "argv0", 5)) {
				if (opt[5] == '=') replace_argv0 = opt + 6;
				else if (opt[5]) *argv = 0;
				else if (*argv) replace_argv0 = *argv++;
			} else {
				argv[0] = 0;
			}
		}
		argv[-1] = (void *)(argc - (argv - argv_orig));
		if (!argv[0]) {
			dprintf(2, "musl libc (" LDSO_ARCH ")\n"
				"Version %s\n"
				"Dynamic Program Loader\n"
				"Usage: %s [options] [--] pathname%s\n",
				__libc_version, ldname,
				__dl_ldd_mode ? "" : " [args]");
			_exit(1);
		}
		fd = open(argv[0], O_RDONLY);
		if (fd < 0) {
			dprintf(2, "%s: cannot load %s: %s\n", ldname, argv[0], strerror(errno));
			_exit(1);
		}
		Ehdr *ehdr = __dl_map_library(fd, &app);
		if (!ehdr) {
			int is_stat = __dl_ldd_mode && __dl_is_static_elf(fd);
			close(fd);
			if (is_stat) {
				dprintf(1, "\tstatically linked\n");
				_exit(0);
			}
			dprintf(2, "%s: %s: Not a valid dynamic program\n", ldname, argv[0]);
			_exit(1);
		}
		close(fd);
		__dl_ldso.name = ldname;
		app.name = argv[0];
		aux[AT_ENTRY] = (size_t)laddr(&app, ehdr->e_entry);
		aux[AT_PHDR] = (size_t)app.phdr;
		aux[AT_PHNUM] = app.phnum;
		aux[AT_PHENT] = app.phentsize;
		aux[AT_BASE] = (size_t)__dl_ldso.base;
		for (size_t *av = auxv; av[0]; av += 2) {
			switch (av[0]) {
			case AT_PHDR:  av[1] = aux[AT_PHDR];  break;
			case AT_PHNUM: av[1] = aux[AT_PHNUM]; break;
			case AT_PHENT: av[1] = aux[AT_PHENT]; break;
			case AT_ENTRY: av[1] = aux[AT_ENTRY]; break;
			case AT_BASE:  av[1] = aux[AT_BASE];  break;
			}
		}
		if (__dl_ldd_mode) {
			for (i = 0; i < (size_t)app.phnum; i++) {
				if (app.phdr[i].p_type == PT_INTERP) {
					__dl_ldso.name = laddr(&app, app.phdr[i].p_vaddr);
					has_interp = 1;
				}
			}
		}
	}

	if (app.tls.size) {
		app.tls_id = __dl_tls_cnt = 1;
		app.static_tls = 1;
#ifdef TLS_ABOVE_TP
		app.tls.offset = GAP_ABOVE_TP;
		app.tls.offset += (-GAP_ABOVE_TP + (uintptr_t)app.tls.image)
			& (app.tls.align - 1);
		__dl_tls_offset = app.tls.offset + app.tls.size;
#else
		__dl_tls_offset = app.tls.offset = app.tls.size
			+ (-((uintptr_t)app.tls.image + app.tls.size)
			& (app.tls.align - 1));
#endif
		__dl_app_tls_slot.mod = app.tls;
		__dl_app_tls_slot.mod.next = 0;
		__dl_app_tls_slot.id = 1;
		__dl_app_tls_slot.alloc_size = app.tls.size;
		__dl_app_tls_slot.alloc_align = app.tls.align;
		__dl_app_tls_slot.in_use = 1;
		__dl_app_tls_slot.owner = &app;
		libc.tls_head = __dl_tls_tail = &__dl_app_tls_slot.mod;
		__dl_tls_slots_head = __dl_tls_slots_tail = &__dl_app_tls_slot;
		__dl_tls_align = MAXP2(__dl_tls_align, app.tls.align);
	}
#ifdef TLS_ABOVE_TP
	if (__dl_tls_offset < GAP_ABOVE_TP)
		__dl_tls_offset = GAP_ABOVE_TP;
#endif
	decode_dyn_local(&app);
	if (__dl_ldd_mode && !kernel_mapped) {
		if (!has_interp) {
			int has_needed = 0;
			for (i = 0; app.dynv[i]; i += 2) {
				if (app.dynv[i] == DT_NEEDED) {
					has_needed = 1;
					break;
				}
			}
			if (!has_needed && !env_preload) {
				dprintf(1, "\tstatically linked\n");
				_exit(0);
			}
		} else {
			dprintf(1, "\t%s (%p)\n", __dl_ldso.name, __dl_ldso.base);
		}
	}
	if (DL_FDPIC) {
		makefuncdescs_local(&app);
		if (!app.loadmap) {
			app.loadmap = (void *)&app_dummy_loadmap;
			app.loadmap->nsegs = 1;
			app.loadmap->segs[0].addr = (size_t)app.map;
			app.loadmap->segs[0].p_vaddr = (size_t)app.map - (size_t)app.base;
			app.loadmap->segs[0].p_memsz = app.map_len;
		}
		argv[-3] = (void *)app.loadmap;
	}

	__dl_app_dso = &app;
	/* Record the main executable's raw DT_INIT / DT_FINI addresses so
	 * __libc_start_main can distinguish crt1.o passing _init/_fini directly
	 * (where ldso must still run DT_INIT_ARRAY) from legacy CSU wrappers. */
	{
		size_t app_init_v = 0, app_fini_v = 0;
		if (search_vec(app.dynv, &app_init_v, DT_INIT) && app_init_v)
			libc.app_dt_init = fpaddr(&app, app_init_v);
		if (search_vec(app.dynv, &app_fini_v, DT_FINI) && app_fini_v)
			libc.app_dt_fini = fpaddr(&app, app_fini_v);
	}
	__dl_ns[0].active = 1;
	__dl_ns[0].head = __dl_ns[0].tail = __dl_ns[0].syms_head = __dl_ns[0].syms_tail = &app;

	__dl_reclaim_gaps(&app);
	__dl_reclaim_gaps(&__dl_ldso);

	__dl_parse_versions(&__dl_ldso);
	__dl_parse_versions(&app);

	dls_argc = (int)(uintptr_t)argv[-1];
	dls_argv = argv;

	if (!__dl_ldd_mode) {
		if (env_audit) __dl_load_audit_list(env_audit, 0, 0);
		if (app.dt_audit) __dl_load_audit_list(app.dt_audit, &app, 1);
		if (app.dt_depaudit) __dl_load_audit_list(app.dt_depaudit, &app, 1);
		__dl_audit_activity(LM_ID_BASE, LA_ACT_ADD);
		__dl_audit_objopen_dso(&app);
	}

	__dl_ldso.deps = (struct dso **)__dl_no_deps;
	__dl_ldso.bfs_built = 1;
	__dl_ldso.ver_checked = 1;
	if (env_preload) __dl_load_preload(env_preload);
	__dl_load_deps(&app);
	if (__dl_ldso_referenced && !__dl_ldso.prev)
		__dl_attach_ldso_to_base_ns();
	for (struct dso *p = __dl_ns[0].head; p; p = p->next) {
		p->in_syms = 1;
		p->nodelete = 1;
	}
	__dl_rebuild_syms(&__dl_ns[0]);

	/* Attach the kernel vDSO last (without in_syms = 1) so it participates in
	 * dl_iterate_phdr / dladdr unwinding without polluting global symbol scope. */
	if (search_vec(auxv, &vdso_base, AT_SYSINFO_EHDR) && vdso_base) {
		Ehdr *ehdr = (void *)vdso_base;
		Phdr *phdr = vdso.phdr = (void *)(vdso_base + ehdr->e_phoff);
		vdso.phnum = ehdr->e_phnum;
		vdso.phentsize = ehdr->e_phentsize;
		for (i = ehdr->e_phnum; i; i--, phdr = (void *)((char *)phdr + ehdr->e_phentsize)) {
			if (phdr->p_type == PT_DYNAMIC)
				vdso.dynv = (void *)(vdso_base + phdr->p_offset);
			if (phdr->p_type == PT_LOAD)
				vdso.base = (void *)(vdso_base - phdr->p_vaddr + phdr->p_offset);
		}
		vdso.name = "";
		vdso.shortname = "linux-gate.so.1";
		vdso.relocated = 1;
		vdso.deps = (struct dso **)__dl_no_deps;
		decode_dyn_local(&vdso);
		__dl_parse_versions(&vdso);
		vdso.prev = __dl_ns[0].tail;
		__dl_ns[0].tail->next = &vdso;
		__dl_ns[0].tail = &vdso;
		if (!__dl_ldd_mode) __dl_audit_objopen_dso(&vdso);
		if (__dl_ldd_mode) {
			const char *vdso_name = vdso.soname ? vdso.soname : "linux-vdso.so.1";
			dprintf(1, "\t%s (%p)\n", vdso_name, (void *)vdso_base);
		}
	}
	if (__dl_ldd_mode) _exit(0);

	for (struct dso *p = &app; p; p = p->next)
		__dl_check_verneed(p);
	if (__dl_ldso_fail && !__dl_ldd_mode) _exit(127);

	for (i = 0; app.dynv[i]; i += 2) {
		if (!DT_DEBUG_INDIRECT && app.dynv[i] == DT_DEBUG)
			app.dynv[i + 1] = (size_t)&_r_debug;
		if (DT_DEBUG_INDIRECT && app.dynv[i] == DT_DEBUG_INDIRECT) {
			size_t *ptr = (size_t *)app.dynv[i + 1];
			*ptr = (size_t)&_r_debug;
		}
		if (app.dynv[i] == DT_DEBUG_INDIRECT_REL) {
			size_t *ptr = (size_t *)((size_t)&app.dynv[i] + app.dynv[i + 1]);
			*ptr = (size_t)&_r_debug;
		}
	}

	/* Allocate constructor queue and initial TLS before final relocations
	 * could bind malloc/calloc to an uninitialized application allocator. */
	main_ctor_queue = __dl_queue_ctors(&app);

	__rseq_init_layout(aux);
	__dl_tls_align = MAXP2(__dl_tls_align, norm_tls_align(__rseq_align));
	__dl_tls_align = MAXP2(__dl_tls_align, norm_tls_align(2 * sizeof(void *)));
	__dl_tls_align = MAXP2(__dl_tls_align, norm_tls_align(__alignof__(struct { long long __ll; long double __ld; })));
	__dl_static_tls_offset = __dl_tls_offset;
	__dl_static_tls_limit = (__dl_static_tls_surplus <= SIZE_MAX - __dl_static_tls_offset)
		? __dl_static_tls_offset + __dl_static_tls_surplus
		: SIZE_MAX;
	__dl_update_tls_size();
	__dl_dtv_installed_cnt = __dl_tls_cnt;
	DL_DBG(D_TLS, "initial TLS: static_offset=%zu surplus=%zu (%s) limit=%zu tls_size=%zu",
		__dl_static_tls_offset, __dl_static_tls_surplus, __dl_tls_surplus_note,
		__dl_static_tls_limit, libc.tls_size);

	void *initial_tls = builtin_tls;
	if (libc.tls_size > sizeof builtin_tls || __dl_tls_align > MIN_TLS_ALIGN || __rseq_tail > 0) {
		initial_tls = calloc(libc.tls_size, 1);
		if (!initial_tls) {
			dprintf(2, "%s: Error getting %zu bytes thread-local storage: %m\n",
				argv[0], libc.tls_size);
			_exit(127);
		}
	}

	if (initial_tls != builtin_tls) {
		if (__init_tp(__copy_tls(initial_tls)) < 0)
			a_crash();
	} else {
		size_t tmp_tls_size = libc.tls_size;
		pthread_t self = __pthread_self();
		libc.tls_size = sizeof builtin_tls;
		if (__copy_tls((void *)builtin_tls) != self) a_crash();
		libc.tls_size = tmp_tls_size;
	}
	__init_ssp((void *)aux[AT_RANDOM]);
	__rseq_register_main();
	__dl_initial_tls_ready = 1;

	/* Initialize __libc_stack_end before COPY relocations and PT_GNU_RELRO
	 * protection so executables copying __libc_stack_end into .data.rel.ro
	 * capture the stack pointer rather than NULL. */
	{
		extern void *__libc_stack_end;
		__libc_stack_end = (void *)(argv - 1);
	}

	/* Relocation order:
	 *   1. Shared libraries (including any shared sanitizer runtime)
	 *   2. Main executable (honors COPY relocations from step 1)
	 *   3. libc.so itself (honors main-program COPY relocations and binds
	 *      only to already-relocated sanitizer/preload interceptors) */
	reloc_all_local(app.next);
	reloc_all_local(&app);
	reloc_one_local(&__dl_ldso);
	adjust_dyn_ptrs(&__dl_ldso);

	if (__dl_ldso_fail) _exit(127);
	if (__dl_ldd_mode) _exit(0);

	if (find_sym_local(__dl_ns[0].head, "malloc", 1).dso != &__dl_ldso)
		__malloc_replaced = 1;
	if (find_sym_local(__dl_ns[0].head, "aligned_alloc", 1).dso != &__dl_ldso)
		__aligned_alloc_replaced = 1;

	__dl_runtime = 1;

	_r_debug.r_version = 1;
	_r_debug.r_brk = (size_t)dl_debug_state;
	_r_debug.r_map = (void *)__dl_ns[0].head;
	_r_debug.r_ldbase = (size_t)__dl_ldso.base;
	_r_debug.r_state = RT_CONSISTENT;
	_dl_debug_state();

	__dl_audit_activity(LM_ID_BASE, LA_ACT_CONSISTENT);
	__dl_audit_preinit();

	if (replace_argv0) argv[0] = replace_argv0;
	dls_argc = (int)(uintptr_t)argv[-1];
	dls_argv = argv;

	errno = 0;

	CRTJMP((void *)aux[AT_ENTRY], argv - 1);
	for (;;);
}
