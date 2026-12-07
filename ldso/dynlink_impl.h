#ifndef _LDSO_DYNLINK_IMPL_H
#define _LDSO_DYNLINK_IMPL_H

/* Internal dynamic linker header shared across ldso/ translation units.
 *
 * Every symbol declared here carries hidden visibility so cross-module calls
 * inside libc.so resolve to direct PC-relative branches at link time without
 * PLT/GOT indirection or dynamic symbol table pollution.
 *
 * BOOTSTRAP INVARIANT: Stage 1 (_dlstart_c in dlstart.c), Stage 2 (__dls2),
 * and Stage 2b (__dls2b) run before ldso finishes self-relocating and setting
 * up the thread pointer. Code executed in those stages must remain in
 * dlstart.c / dynlink.c (or static inline helpers below) and must not invoke
 * cross-TU functions or access TLS. */

#undef _FORTIFY_SOURCE
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef SYSCALL_NO_TLS
#define SYSCALL_NO_TLS 1
#endif

#include <ctype.h>
#include <dlfcn.h>
#include <elf.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <link.h>
#include <setjmp.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/membarrier.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pthread_impl.h"
#include "fork_impl.h"
#include "libc.h"
#include "lock.h"
#include "dynlink.h"
#include "dl_find_object.h"
#include "ifunc.h"

/* Always use libc's internal allocator for dynamic linker metadata so user
 * malloc interposition cannot mix allocators across startup and runtime. */
#define malloc __libc_malloc
#define calloc __libc_calloc
#define realloc __libc_realloc
#define free __libc_free

#define MAXP2(a, b) (-(-(a) & -(b)))
#define ALIGN(x, y) (((x) + (y) - 1) & -(y))
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define countof(a) ((sizeof(a)) / (sizeof((a)[0])))

#ifdef __GNUC__
#define DL_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define DL_ALWAYS_INLINE __attribute__((__always_inline__)) inline
#else
#define DL_UNLIKELY(x) (x)
#define DL_ALWAYS_INLINE inline
#endif

#define DL_NS_MAX 16
#define AUDIT_NS_MAX 16
#define TOTAL_NS_MAX (DL_NS_MAX + AUDIT_NS_MAX)

#define STATIC_TLS_SURPLUS 1664
#define STATIC_TLS_SURPLUS_MAX (16U * 1024U * 1024U)

#define KNOWN_DF1_MASK \
	(DF_1_NOW | DF_1_GLOBAL | DF_1_GROUP | DF_1_NODELETE | DF_1_LOADFLTR | \
	 DF_1_INITFIRST | DF_1_NOOPEN | DF_1_ORIGIN | DF_1_DIRECT | \
	 DF_1_INTERPOSE | DF_1_NODEFLIB | DF_1_PIE)

#define OK_TYPES \
	(1 << STT_NOTYPE | 1 << STT_OBJECT | 1 << STT_FUNC | \
	 1 << STT_COMMON | 1 << STT_TLS | 1 << STT_GNU_IFUNC)
#define OK_BINDS (1 << STB_GLOBAL | 1 << STB_WEAK | 1 << STB_GNU_UNIQUE)

#ifndef ARCH_SYM_REJECT_UND
#define ARCH_SYM_REJECT_UND(s) 0
#endif

/* Architecture constants for ELF verification and /etc/ld.so.cache entries. */
#if defined(__x86_64__) && !defined(__ILP32__)
#define LDCACHE_ARCH_FLAG 0x0300
#define LDCACHE_ELF_CLASS ELFCLASS64
#define LDCACHE_ELF_MACHINE EM_X86_64
#elif defined(__x86_64__) && defined(__ILP32__)
#define LDCACHE_ARCH_FLAG 0x0800
#define LDCACHE_ELF_CLASS ELFCLASS32
#define LDCACHE_ELF_MACHINE EM_X86_64
#elif defined(__aarch64__)
#define LDCACHE_ARCH_FLAG 0x0a00
#define LDCACHE_ELF_CLASS ELFCLASS64
#define LDCACHE_ELF_MACHINE EM_AARCH64
#elif defined(__i386__)
#define LDCACHE_ARCH_FLAG 0x0000
#define LDCACHE_ELF_CLASS ELFCLASS32
#define LDCACHE_ELF_MACHINE EM_386
#elif defined(__riscv) && __riscv_xlen == 32
#define LDCACHE_ARCH_FLAG 0x0f00
#define LDCACHE_ELF_CLASS ELFCLASS32
#define LDCACHE_ELF_MACHINE EM_RISCV
#elif defined(__riscv) && __riscv_xlen == 64
#define LDCACHE_ARCH_FLAG 0x1000
#define LDCACHE_ELF_CLASS ELFCLASS64
#define LDCACHE_ELF_MACHINE EM_RISCV
#else
#define LDCACHE_ARCH_FLAG (-1)
#define LDCACHE_ELF_CLASS (sizeof(void *) == 8 ? ELFCLASS64 : ELFCLASS32)
#endif

/* LD_DEBUG diagnostic category flags. */
enum {
	D_LIBS     = 1U << 0,
	D_FILES    = 1U << 1,
	D_SYMBOLS  = 1U << 2,
	D_BINDINGS = 1U << 3,
	D_VERSIONS = 1U << 4,
	D_RELOC    = 1U << 5,
	D_SCOPES   = 1U << 6,
	D_TLS      = 1U << 7,
	D_ALL      = 0xffU
};

/* ELF symbol-version lookup request modes and match ranks.
 *
 * ELF DT_VERSYM encodes 15-bit version index (VERSYM_VERSION = 0x7fff) plus
 * bit 15 (VERSYM_HIDDEN = 0x8000):
 *   - Index 0 (VER_NDX_LOCAL): local symbol, never visible externally.
 *   - Index 1 (VER_NDX_GLOBAL): unversioned global symbol.
 *   - Index 2 (VER_NDX_BASE): base version definition (typically SONAME).
 *   - Index >= 2 without VERSYM_HIDDEN: default versioned definition (@@).
 *   - Index >= 2 with VERSYM_HIDDEN: hidden/non-default compat definition (@).
 *
 * Unversioned callers (SYMVER_UNVER) prefer VER_NDX_GLOBAL or VER_NDX_BASE
 * (SYMVER_MATCH_EXACT) and only fall back to a unique non-hidden versioned
 * symbol (SYMVER_MATCH_FALLBACK). */
#define VER_NDX_BASE 2

enum {
	SYMVER_MATCH_NONE     = 0,
	SYMVER_MATCH_FALLBACK = 1,
	SYMVER_MATCH_EXACT    = 2
};

enum symver_mode {
	SYMVER_DLSYM,
	SYMVER_UNVER,
	SYMVER_EXACT,
	SYMVER_DLVSYM,
};

struct symver_req {
	enum symver_mode mode;
	const char *name;
	uint32_t hash;
	int is_hidden;
};

struct debug {
	int ver;
	void *head;
	void (*bp)(void);
	int state;
	void *base;
};

struct td_index {
	size_t args[2];
	struct td_index *next;
};

struct verinfo {
	const char *name;
	const char *file;
	uint32_t hash;
	uint16_t flags;
	uint16_t is_def;
};

/* Internal loaded-object descriptor.
 *
 * ABI INVARIANT: The leading five members (base/loadmap, name, dynv, next,
 * prev) MUST match struct link_map in <link.h> because DSO pointers are
 * exposed directly as struct link_map * through _r_debug, dlinfo, dladdr1,
 * _dl_find_object, and rtld-audit callbacks. */
struct dso {
#if DL_FDPIC
	struct fdpic_loadmap *loadmap;
#else
	unsigned char *base;
#endif
	char *name;
	size_t *dynv;
	struct dso *next, *prev;

	Phdr *phdr;
	int phnum;
	size_t phentsize;
	Sym *syms;
	Elf_Symndx *hashtab;
	uint32_t *ghashtab;
	Versym *versym;
	const Verdef *verdef;
	size_t verdefnum;
	const Verneed *verneed;
	size_t verneednum;
	size_t strsz;
	struct verinfo *verinfo;
	size_t nverinfo;
	char has_verdefnum;
	char has_verneednum;
	char *strings;
	struct dso *syms_next, *lazy_next;
	size_t *lazy, lazy_cnt;
	unsigned char *map;
	size_t map_len;
	dev_t dev;
	ino_t ino;
	char relocated;
	char constructed;
	char kernel_mapped;
	char mark;
	char bfs_built;
	char runtime_loaded;
	char static_tls;
	char ver_checked;
	char has_runpath;
	char nodelete;
	char is_interpose;
	char in_syms;
	char tmp_syms;
	char unloading;
	unsigned char dyn_adjusted;
	unsigned long unload_gen;
	size_t flags, flags1;
	size_t direct_opencount;
	struct dso **sym_deps;
	size_t nsym_deps, cap_sym_deps;
	unsigned char *tls_runtime_buf;
	const char *soname;
	const char *dt_audit, *dt_depaudit;
	struct dso *deep_scope;
	Lmid_t nsid;
	struct dso **deps, *needed_by;
	size_t ndeps_direct;
	size_t next_dep;
	pthread_t ctor_visitor;
	char *rpath_orig, *rpath, *origin;
	struct tls_module tls;
	size_t tls_id;
	size_t relro_start, relro_end;
	uintptr_t *new_dtv;
	unsigned char *new_tls;
	struct td_index *td_index;
	struct dso *fini_next;
	char *shortname;
	uintptr_t audit_cookie[AUDIT_NS_MAX];
	uint32_t audit_flags[AUDIT_NS_MAX];
	uint32_t audit_opened_mask;
#if DL_FDPIC
	unsigned char *base;
#else
	struct fdpic_loadmap *loadmap;
#endif
	struct funcdesc {
		void *addr;
		size_t *got;
	} *funcdescs;
	size_t *got;
	char buf[];
};

#if !DL_FDPIC
typedef char __dso_link_map_check[
	offsetof(struct dso, base) == offsetof(struct link_map, l_addr) &&
	offsetof(struct dso, name) == offsetof(struct link_map, l_name) &&
	offsetof(struct dso, dynv) == offsetof(struct link_map, l_ld) &&
	offsetof(struct dso, next) == offsetof(struct link_map, l_next) &&
	offsetof(struct dso, prev) == offsetof(struct link_map, l_prev)
	? 1 : -1];
#endif

struct symdef {
	Sym *sym;
	struct dso *dso;
};

struct dso_ns {
	int active;
	int reserved;
	struct dso *head;
	struct dso *tail;
	struct dso *syms_head;
	struct dso *syms_tail;
};

struct audit_mod {
	int active;
	Lmid_t nsid;
	struct dso *dso;
	unsigned int version;
	uintptr_t ns_cookie[DL_NS_MAX];
	unsigned int (*la_version)(unsigned int);
	void (*la_activity)(uintptr_t *, unsigned int);
	char *(*la_objsearch)(const char *, uintptr_t *, unsigned int);
	unsigned int (*la_objopen)(struct link_map *, Lmid_t, uintptr_t *);
	void (*la_preinit)(uintptr_t *);
	uintptr_t (*la_symbind32)(Elf32_Sym *, unsigned int, uintptr_t *, uintptr_t *, unsigned int *, const char *);
	uintptr_t (*la_symbind64)(Elf64_Sym *, unsigned int, uintptr_t *, uintptr_t *, unsigned int *, const char *);
	unsigned int (*la_objclose)(uintptr_t *);
};

struct tls_slot {
	struct tls_module mod;
	size_t id;
	size_t alloc_size;
	size_t alloc_align;
	unsigned long gen;
	int in_use;
	struct dso *owner;
	struct tls_slot *next;
};

/* Shared dynamic linker state (defined in dynlink.c / dl_*.c). */
extern hidden struct dso __dl_ldso;
extern hidden struct dso_ns __dl_ns[TOTAL_NS_MAX];
extern hidden struct dso *__dl_app_dso;
extern hidden struct dso *__dl_fini_head;
extern hidden struct dso *__dl_lazy_head;
extern hidden char *__dl_env_path;
extern hidden char *__dl_sys_path;
extern hidden int __dl_ldso_referenced;
extern hidden unsigned long long __dl_gencnt;
extern hidden unsigned long long __dl_gencnt_subs;
extern hidden unsigned long __dl_cur_unload_gen;
extern hidden int __dl_runtime;
extern hidden int __dl_ldd_mode;
extern hidden int __dl_env_bind_now;
extern hidden int __dl_ldso_fail;
extern hidden int __dl_noload;
extern hidden int __dl_shutting_down;
extern hidden int __dl_initial_tls_ready;
extern hidden jmp_buf *__dl_rtld_fail;
extern hidden pthread_rwlock_t __dl_lock;
extern hidden pthread_mutex_t __dl_init_fini_lock;
extern hidden pthread_cond_t __dl_ctor_cond;
extern hidden volatile pthread_t __dl_wrlock_owner;
extern hidden struct dso *__dl_builtin_deps[2];
extern hidden struct dso *const __dl_no_deps[1];

extern hidden struct tls_slot __dl_app_tls_slot;
extern hidden struct tls_slot *__dl_tls_slots_head, *__dl_tls_slots_tail;
extern hidden struct tls_module *__dl_tls_tail;
extern hidden size_t __dl_tls_cnt, __dl_tls_offset, __dl_tls_align, __dl_dtv_installed_cnt;
extern hidden size_t __dl_static_tls_offset, __dl_static_tls_limit;
extern hidden size_t __dl_static_tls_surplus;
extern hidden const char *__dl_tls_surplus_note;

extern hidden unsigned __dl_debug_mask;
extern hidden struct audit_mod __dl_auditors[AUDIT_NS_MAX];
extern hidden size_t __dl_nauditors;

extern struct r_debug _r_debug;
extern void _dl_debug_state(void);

#define DL_DBG(cat, ...) do { \
	if (DL_UNLIKELY((__dl_debug_mask & (cat)) != 0)) \
		__dl_dbg((cat), __VA_ARGS__); \
} while (0)

/* Inline bootstrap-safe string compare (avoids PLT/IFUNC calls in Stage 2). */
static inline int dl_strcmp(const char *l, const char *r)
{
	for (; *l == *r && *l; l++, r++);
	return *(const unsigned char *)l - *(const unsigned char *)r;
}
#define strcmp(l, r) dl_strcmp(l, r)

/* Compute load address for a virtual address in a given DSO. */
#if DL_FDPIC
static inline void *laddr(const struct dso *p, size_t v)
{
	size_t j = 0;
	if (!p->loadmap) return p->base + v;
	for (j = 0; v - p->loadmap->segs[j].p_vaddr >= p->loadmap->segs[j].p_memsz; j++);
	return (void *)(v - p->loadmap->segs[j].p_vaddr + p->loadmap->segs[j].addr);
}
static inline void *laddr_pg(const struct dso *p, size_t v)
{
	size_t j = 0;
	size_t pgsz = PAGE_SIZE;
	if (!p->loadmap) return p->base + v;
	for (j = 0; ; j++) {
		size_t a = p->loadmap->segs[j].p_vaddr;
		size_t b = a + p->loadmap->segs[j].p_memsz;
		a &= -pgsz;
		b += pgsz - 1;
		b &= -pgsz;
		if (v - a < b - a) break;
	}
	return (void *)(v - p->loadmap->segs[j].p_vaddr + p->loadmap->segs[j].addr);
}
static inline void (*fdbarrier(void *p))()
{
	void (*fd)();
	__asm__("" : "=r"(fd) : "0"(p));
	return fd;
}
#define fpaddr(p, v) fdbarrier((&(struct funcdesc){ laddr(p, v), (p)->got }))
#else
#define laddr(p, v) (void *)((p)->base + (v))
#define laddr_pg(p, v) laddr(p, v)
#define fpaddr(p, v) ((void (*)())laddr(p, v))
#endif

static inline void decode_vec(size_t *v, size_t *a, size_t cnt)
{
	size_t i;
	for (i = 0; i < cnt; i++) a[i] = 0;
	for (; v[0]; v += 2) {
		if (v[0] - 1 < cnt - 1) {
			if (v[0] < 8 * sizeof(long))
				a[0] |= 1UL << v[0];
			a[v[0]] = v[1];
		}
	}
}

static inline int search_vec(size_t *v, size_t *r, size_t key)
{
	for (; v[0] != key; v += 2)
		if (!v[0]) return 0;
	*r = v[1];
	return 1;
}

static inline uint32_t sysv_hash(const char *s0)
{
	const unsigned char *s = (const void *)s0;
	uint_fast32_t h = 0;
	while (*s) {
		h = 16 * h + *s++;
		h ^= (h >> 24) & 0xf0;
	}
	return h & 0xfffffff;
}

static inline uint32_t gnu_hash(const char *s0)
{
	const unsigned char *s = (const void *)s0;
	uint_fast32_t h = 5381;
	for (; *s; s++)
		h += h * 32 + *s;
	return h;
}

static inline const char *ver_str(const struct dso *p, uint32_t off)
{
	if (!p->strings) return 0;
	if (p->strsz) {
		if (off >= p->strsz) return 0;
		const char *s = p->strings + off;
		if (!memchr(s, 0, p->strsz - off)) return 0;
		return s;
	}
	return p->strings + off;
}

static inline size_t count_syms(struct dso *p)
{
	if (p->hashtab) return p->hashtab[1];

	size_t nsym, i;
	uint32_t *buckets = p->ghashtab + 4 + (p->ghashtab[2] * sizeof(size_t) / 4);
	uint32_t *hashval;
	for (i = nsym = 0; i < p->ghashtab[0]; i++) {
		if (buckets[i] > nsym)
			nsym = buckets[i];
	}
	if (nsym) {
		hashval = buckets + p->ghashtab[0] + (nsym - p->ghashtab[1]);
		do nsym++;
		while (!(*hashval++ & 1));
	}
	return nsym;
}

static inline size_t norm_tls_align(size_t a)
{
	size_t p = 1;
	if (!a) return 1;
	while (p < a && p <= SIZE_MAX / 2) p <<= 1;
	return p;
}

static inline unsigned char *static_tls_slot(pthread_t td, const struct dso *p)
{
#ifdef TLS_ABOVE_TP
	return (unsigned char *)td + sizeof(struct pthread) + p->tls.offset;
#else
	return (unsigned char *)td - p->tls.offset;
#endif
}

static inline void init_tls_slot(unsigned char *dst, const struct tls_module *tls)
{
	if (tls->len) memcpy(dst, tls->image, tls->len);
	if (tls->size > tls->len)
		memset(dst + tls->len, 0, tls->size - tls->len);
}

static inline int dl_ehdr_arch_ok(const Ehdr *eh)
{
	if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0
	    || eh->e_ident[EI_CLASS] != LDCACHE_ELF_CLASS
	    || eh->e_ident[EI_DATA] != (__BYTE_ORDER == __LITTLE_ENDIAN ? ELFDATA2LSB : ELFDATA2MSB)
	    || (eh->e_type != ET_DYN && eh->e_type != ET_EXEC))
		return 0;
#ifdef LDCACHE_ELF_MACHINE
	if (eh->e_machine != LDCACHE_ELF_MACHINE)
		return 0;
#endif
	return 1;
}

static inline int sym_matches_elf(Sym *sym, int need_def)
{
	if (!sym->st_shndx) {
		if (need_def || (sym->st_info & 0xf) == STT_TLS || ARCH_SYM_REJECT_UND(sym))
			return 0;
	}
	if (!sym->st_value && (sym->st_info & 0xf) != STT_TLS)
		return 0;
	if (!(1 << (sym->st_info & 0xf) & OK_TYPES)) return 0;
	if (!(1 << (sym->st_info >> 4) & OK_BINDS)) return 0;
	if ((sym->st_other & 3) == STV_HIDDEN || (sym->st_other & 3) == STV_INTERNAL)
		return 0;
	return 1;
}

static inline int symver_classify(struct dso *dso, size_t sym_idx, Sym *sym, const struct symver_req *req)
{
	if (!dso->versym) return SYMVER_MATCH_EXACT;

	uint16_t raw = dso->versym[sym_idx];
	uint16_t ndx = raw & VERSYM_VERSION;
	int is_hidden = (raw & VERSYM_HIDDEN) != 0;

	if (ndx == VER_NDX_LOCAL || ndx >= VER_NDX_LORESERVE)
		return SYMVER_MATCH_NONE;

	if (req->mode == SYMVER_DLSYM) {
		if (ndx == VER_NDX_GLOBAL) return SYMVER_MATCH_EXACT;
		return is_hidden ? SYMVER_MATCH_NONE : SYMVER_MATCH_EXACT;
	}

	if (req->mode == SYMVER_UNVER) {
		if (ndx == VER_NDX_GLOBAL || ndx == VER_NDX_BASE)
			return SYMVER_MATCH_EXACT;
		return is_hidden ? SYMVER_MATCH_NONE : SYMVER_MATCH_FALLBACK;
	}

	if (ndx == VER_NDX_GLOBAL) {
		if (req->mode == SYMVER_DLVSYM) return SYMVER_MATCH_NONE;
		return (!req->is_hidden && !is_hidden) ? SYMVER_MATCH_FALLBACK : SYMVER_MATCH_NONE;
	}

	if (ndx >= dso->nverinfo || !dso->verinfo || !dso->verinfo[ndx].name)
		return SYMVER_MATCH_NONE;
	/* Defined symbols must reference a Verdef entry, except COPY-relocated
	 * STT_OBJECT globals in the main executable whose DT_VERSYM still points
	 * to the Verneed slot of the shared library they were copied from. */
	if (sym->st_shndx && !dso->verinfo[ndx].is_def
	    && (dso != __dl_app_dso || (sym->st_info & 0xf) != STT_OBJECT))
		return SYMVER_MATCH_NONE;
	if (dso->verinfo[ndx].hash != req->hash)
		return SYMVER_MATCH_NONE;
	if (strcmp(dso->verinfo[ndx].name, req->name))
		return SYMVER_MATCH_NONE;
	return SYMVER_MATCH_EXACT;
}

/* Reentrant rwlock helpers: rtld-audit callbacks invoked while a thread holds
 * the write lock (__dl_wrlock_owner == self) may re-enter dlsym/dlopen/dlclose
 * without deadlocking on __dl_lock. Both enter helpers return 1 if acquired by
 * this frame and 0 if already held reentrantly. */
static inline int dl_rdlock(void)
{
	if (__dl_wrlock_owner && __dl_wrlock_owner == __pthread_self())
		return 0;
	pthread_rwlock_rdlock(&__dl_lock);
	return 1;
}

static inline void dl_unlock(int acquired)
{
	if (acquired) pthread_rwlock_unlock(&__dl_lock);
}

static inline int dl_wrlock_enter(void)
{
	pthread_t self = __pthread_self();
	if (__dl_wrlock_owner && __dl_wrlock_owner == self)
		return 0;
	pthread_rwlock_wrlock(&__dl_lock);
	__inhibit_ptc();
	__dl_wrlock_owner = self;
	return 1;
}

static inline void dl_wrlock_leave(int acquired)
{
	if (acquired) {
		__dl_wrlock_owner = 0;
		__release_ptc();
		pthread_rwlock_unlock(&__dl_lock);
	}
}

/* dynlink.c: core error, lookup, relocation, TLS, and init/fini routines */
hidden void __dl_error(const char *, ...);
hidden void __dl_decode_dyn(struct dso *);
hidden void __dl_makefuncdescs(struct dso *);
hidden void __dl_add_sym_dep(struct dso *, struct dso *);
hidden void __dl_release_tls_slot(size_t, size_t);
hidden void __dl_rollback_tls(struct tls_module *, size_t, size_t, size_t, size_t);
hidden void __dl_update_tls_size(void);
hidden void __dl_install_new_tls(uintptr_t *);
hidden void __dl_reloc_one(struct dso *);
hidden void __dl_reloc_all(struct dso *);
hidden void __dl_redo_lazy_relocs(void);
hidden struct dso **__dl_queue_ctors(struct dso *);
hidden void __dl_do_init_fini(struct dso **);
hidden struct symdef __dl_find_sym(struct dso *, const char *, int);
hidden struct symdef __dl_find_sym_ver(struct dso *, const char *, int, int, const struct symver_req *);
hidden struct symdef __dl_find_sym_single(struct dso *, const char *, int, const struct symver_req *);
hidden struct symdef __dl_find_sym_ns(Lmid_t, const char *, int, const struct symver_req *);
hidden struct symdef __dl_find_sym_deep_next(struct dso *, struct dso *, const char *, const struct symver_req *);

/* dl_debug.c: LD_DEBUG diagnostics, AT_SECURE env scrubbing, TLS surplus */
hidden void __dl_dbg(unsigned, const char *, ...);
hidden void __dl_dbg_warn(const char *, ...);
hidden void __dl_scrub_secure_env(char **);
hidden void __dl_parse_ld_debug(const char *, const char *);
hidden void __dl_parse_tls_surplus(void);

/* dl_symver.c: ELF symbol versioning & ABI compatibility symbol dispatch */
hidden const char *__dl_map_versioned_sym(const char *, const struct symver_req *);
hidden struct symdef __dl_resolve_compat_sym(struct dso *, const char *, const struct symver_req *);
#ifdef __i386__
hidden struct symdef __dl_remap_i386_abi32(const char *, struct symdef);
#endif
hidden void __dl_parse_versions(struct dso *);
hidden void __dl_check_verneed(struct dso *);

/* dl_cache.c: /etc/ld.so.cache parser & lookup */
hidden int __dl_cache_open(const char *, char *, size_t);

/* dl_load.c: ELF mapping, search paths, coexistence, and dependency loading */
hidden void __dl_free_dso(struct dso *);
hidden void *__dl_map_library(int, struct dso *);
hidden void __dl_reclaim_gaps(struct dso *);
hidden int __dl_fixup_rpath(struct dso *, char *, size_t);
hidden void __dl_ensure_sys_path(void);
hidden int __dl_is_reserved_lib(const char *);
hidden void __dl_attach_ldso_to_base_ns(void);
hidden struct dso *__dl_load_library(const char *, struct dso *, Lmid_t);
hidden void __dl_load_deps(struct dso *);
hidden void __dl_extend_bfs_deps(struct dso *);
hidden void __dl_load_preload(char *);
hidden void __dl_rebuild_syms(struct dso_ns *);
hidden int __dl_is_static_elf(int);

/* dl_audit.c: rtld-audit (LD_AUDIT / DT_AUDIT / DT_DEPAUDIT) subsystem */
hidden size_t __dl_audit_symbind(struct dso *, struct dso *, Sym *, size_t, const char *, unsigned int);
hidden const char *__dl_audit_objsearch(struct dso *, const char *, unsigned int, char *, size_t);
hidden void __dl_audit_activity(Lmid_t, unsigned int);
hidden void __dl_audit_objopen_dso(struct dso *);
hidden void __dl_audit_objclose_dso(struct dso *);
hidden void __dl_audit_load_dso_auditors(struct dso *);
hidden void __dl_audit_preinit(void);
hidden void __dl_load_audit_list(const char *, struct dso *, int);

/* dl_inspect.c: address-to-DSO lookup */
hidden struct dso *__dl_addr2dso(size_t);

#endif
