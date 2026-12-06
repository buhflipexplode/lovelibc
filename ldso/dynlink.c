#define _GNU_SOURCE
#define SYSCALL_NO_TLS 1
#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <elf.h>
#include <endian.h>
#include <sys/mman.h>
#include <limits.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#include <link.h>
#include <setjmp.h>
#include <pthread.h>
#include <ctype.h>
#include <dlfcn.h>
#include <semaphore.h>
#include <sys/membarrier.h>
#include "pthread_impl.h"
#include "fork_impl.h"
#include "libc.h"
#include "lock.h"
#include "dynlink.h"
#include "dl_find_object.h"
#include "ifunc.h"

static size_t ldso_page_size;
/* libc.h may have defined a macro for dynamic PAGE_SIZE already, but
 * PAGESIZE is only defined if it's constant for the arch. */
#ifndef PAGESIZE
#undef PAGE_SIZE
#define PAGE_SIZE ldso_page_size
#endif

#define malloc __libc_malloc
#define calloc __libc_calloc
#define realloc __libc_realloc
#define free __libc_free

static void error_impl(const char *, ...);
static void error_noop(const char *, ...);
static void (*error)(const char *, ...) = error_noop;

static void set_errno_impl(int);
static void set_errno_noop(int);
static void (*set_errno)(int) = set_errno_noop;

#define MAXP2(a,b) (-(-(a)&-(b)))
#define ALIGN(x,y) ((x)+(y)-1 & -(y))

#define container_of(p,t,m) ((t*)((char *)(p)-offsetof(t,m)))
#define countof(a) ((sizeof (a))/(sizeof (a)[0]))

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

#define DL_NS_MAX 16
#define AUDIT_NS_MAX 16
#define TOTAL_NS_MAX (DL_NS_MAX + AUDIT_NS_MAX)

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

struct symdef {
	Sym *sym;
	struct dso *dso;
};

typedef void (*stage3_func)(size_t *, size_t *);

static struct builtin_tls {
	char c;
	struct pthread pt;
	void *space[16];
} builtin_tls[1];
#define MIN_TLS_ALIGN offsetof(struct builtin_tls, pt)

#define ADDEND_LIMIT 4096
static size_t *saved_addends, *apply_addends_to;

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

static struct dso ldso;
static struct dso_ns dso_ns[TOTAL_NS_MAX];
static struct audit_mod auditors[AUDIT_NS_MAX];
static size_t nauditors;
static volatile pthread_t audit_wrlock_owner;
static int initial_tls_ready;
static struct dso *app_dso, *fini_head, *lazy_head;
static char *env_path, *sys_path;
static int sys_path_custom;
#if defined(__x86_64__) && !defined(__ILP32__)
static const char default_sys_path[] =
	"/lib:/usr/local/lib:/usr/lib:/lib/x86_64-linux-gnu:/usr/lib/x86_64-linux-gnu";
#elif defined(__aarch64__)
static const char default_sys_path[] =
	"/lib:/usr/local/lib:/usr/lib:/lib/aarch64-linux-gnu:/usr/lib/aarch64-linux-gnu";
#elif defined(__i386__)
static const char default_sys_path[] =
	"/lib:/usr/local/lib:/usr/lib:/lib/i386-linux-gnu:/usr/lib/i386-linux-gnu";
#elif defined(__riscv) && __riscv_xlen == 64
static const char default_sys_path[] =
	"/lib:/usr/local/lib:/usr/lib:/lib/riscv64-linux-gnu:/usr/lib/riscv64-linux-gnu";
#else
static const char default_sys_path[] = "/lib:/usr/local/lib:/usr/lib";
#endif
static unsigned long long gencnt, gencnt_subs;
static unsigned long cur_unload_gen;
static int runtime;
static int ldd_mode;

static int dynlink_rdlock(void);
static void dynlink_unlock(int);
static size_t audit_symbind(struct dso *, struct dso *, Sym *, size_t, const char *, unsigned int);
static const char *audit_objsearch(struct dso *, const char *, unsigned int, char *, size_t);
static void audit_activity(Lmid_t, unsigned int);
static void audit_objopen_dso(struct dso *);
static void audit_objclose_dso(struct dso *);
static void audit_load_dso_auditors(struct dso *);
static void audit_preinit(void);
static void load_audit_list(const char *, struct dso *, int);
static int env_bind_now;
static int ldso_fail;
static int noload;
static int shutting_down;
static jmp_buf *rtld_fail;
static pthread_rwlock_t lock;
struct r_debug _r_debug;
#define debug _r_debug

static int dynlink_rdlock(void)
{
	if (audit_wrlock_owner && audit_wrlock_owner == __pthread_self())
		return 0;
	pthread_rwlock_rdlock(&lock);
	return 1;
}

static void dynlink_unlock(int locked)
{
	if (locked) pthread_rwlock_unlock(&lock);
}
#define STATIC_TLS_SURPLUS 1664
#define STATIC_TLS_SURPLUS_MAX (16U * 1024U * 1024U)
#define KNOWN_DF1_MASK (DF_1_NOW|DF_1_GLOBAL|DF_1_GROUP|DF_1_NODELETE|DF_1_LOADFLTR|DF_1_INITFIRST|DF_1_NOOPEN|DF_1_ORIGIN|DF_1_DIRECT|DF_1_INTERPOSE|DF_1_NODEFLIB|DF_1_PIE)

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

static unsigned ld_debug_mask;
static int ld_debug_fd = 2;
static size_t static_tls_surplus = STATIC_TLS_SURPLUS;
static const char *tls_surplus_note = "default";

static void ld_write_all(int fd, const char *p, size_t n)
{
	while (n > 0) {
		long r = __syscall(SYS_write, fd, p, n);
		if (r == -EINTR) continue;
		if (r <= 0) break;
		p += r;
		n -= (size_t)r;
	}
}

static void ld_dbg_vfmt(int fd, const char *fmt, va_list ap)
{
	int saved_errno = errno;
	char line[512];
	long pid = __syscall(SYS_getpid);
	int pfx = snprintf(line, sizeof line, "%ld:\t", pid);
	if (pfx < 0) {
		errno = saved_errno;
		return;
	}
	size_t pos = (size_t)pfx;
	if (pos >= sizeof line - 2) pos = sizeof line - 2;
	int n = vsnprintf(line + pos, sizeof line - pos - 1, fmt, ap);
	if (n > 0) {
		pos += (size_t)n;
		if (pos > sizeof line - 1) pos = sizeof line - 1;
	}
	if (!pos || line[pos - 1] != '\n')
		line[pos++] = '\n';
	ld_write_all(fd, line, pos);
	errno = saved_errno;
}

static void ld_dbg(unsigned cat, const char *fmt, ...)
{
	if (!(ld_debug_mask & cat)) return;
	va_list ap;
	va_start(ap, fmt);
	ld_dbg_vfmt(ld_debug_fd, fmt, ap);
	va_end(ap);
}

static void ld_dbg_warn(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	ld_dbg_vfmt(ld_debug_fd, fmt, ap);
	va_end(ap);
}

static void scrub_secure_env(char **envp)
{
	size_t r, w = 0;
	if (!envp) return;
	for (r = 0; envp[r]; r++) {
		const char *e = envp[r];
		if (!strncmp(e, "LD_DEBUG=", 9) || !strncmp(e, "LD_DEBUG_OUTPUT=", 16)
		    || !strncmp(e, "LD_AUDIT=", 9))
			continue;
		envp[w++] = envp[r];
	}
	envp[w] = 0;
}

static void parse_ld_debug(const char *s, const char *out_path)
{
	static const struct { const char *name; unsigned bit; } cats[] = {
		{ "libs", D_LIBS },
		{ "files", D_FILES },
		{ "symbols", D_SYMBOLS },
		{ "bindings", D_BINDINGS },
		{ "versions", D_VERSIONS },
		{ "reloc", D_RELOC },
		{ "scopes", D_SCOPES },
		{ "tls", D_TLS },
		{ "all", D_ALL },
	};
	char bad_toks[4][48];
	size_t nbad = 0;
	int want_help = 0;
	unsigned mask = 0;

	if (!s || !*s) return;
	for (const char *p = s; *p; ) {
		while (*p == ',' || *p == ':' || *p == ' ' || *p == '\t' || *p == '\n')
			p++;
		if (!*p) break;
		const char *start = p;
		while (*p && *p != ',' && *p != ':' && *p != ' ' && *p != '\t' && *p != '\n')
			p++;
		size_t len = (size_t)(p - start);
		int neg = 0;
		if (len && *start == '-') {
			neg = 1;
			start++;
			len--;
		}
		if (!len) continue;
		if (len == 4 && !memcmp(start, "help", 4)) {
			if (!neg) want_help = 1;
			continue;
		}
		unsigned bit = 0;
		for (size_t i = 0; i < sizeof cats / sizeof cats[0]; i++) {
			if (strlen(cats[i].name) == len && !memcmp(start, cats[i].name, len)) {
				bit = cats[i].bit;
				break;
			}
		}
		if (bit) {
			if (neg) mask &= ~bit;
			else mask |= bit;
		} else if (nbad < 4) {
			size_t cp = len < sizeof bad_toks[0] - 1 ? len : sizeof bad_toks[0] - 1;
			memcpy(bad_toks[nbad], start, cp);
			bad_toks[nbad][cp] = 0;
			nbad++;
		}
	}
	if (want_help) {
		static const char help_msg[] =
			"Valid options for the LD_DEBUG environment variable are:\n\n"
			"  libs        display library search paths\n"
			"  files       display progress for input file\n"
			"  symbols     display symbol table processing\n"
			"  bindings    display information about symbol binding\n"
			"  versions    display version dependencies\n"
			"  reloc       display relocation processing\n"
			"  scopes      display scope information\n"
			"  tls         display TLS layout and DTV updates\n"
			"  all         all previous options combined\n"
			"  help        display this help message and exit\n\n"
			"Prefix an option with '-' to disable it. To direct debug output\n"
			"to a file instead of stderr, set LD_DEBUG_OUTPUT=<path> (<path>.<pid>).\n";
		ld_write_all(1, help_msg, sizeof help_msg - 1);
		_exit(0);
	}
	ld_debug_mask = mask;
	if (mask && out_path && *out_path) {
		char opath[PATH_MAX];
		long pid = __syscall(SYS_getpid);
		int n = snprintf(opath, sizeof opath, "%s.%ld", out_path, pid);
		if (n > 0 && (size_t)n < sizeof opath) {
			int fd = open(opath, O_WRONLY|O_APPEND|O_CREAT|O_NOFOLLOW|O_CLOEXEC, 0666);
			if (fd >= 0) ld_debug_fd = fd;
		}
	}
	for (size_t i = 0; i < nbad; i++)
		ld_dbg_warn("warning: unrecognized LD_DEBUG option '%s'; try LD_DEBUG=help", bad_toks[i]);
}

static void parse_tls_surplus(void)
{
	if (libc.secure) {
		tls_surplus_note = "ignored (AT_SECURE)";
		return;
	}
	const char *s = getenv("LOVELIBC_TLS_SURPLUS");
	if (!s || !*s) {
		tls_surplus_note = "default";
		return;
	}
	if (*s < '0' || *s > '9') {
		tls_surplus_note = "invalid (using default)";
		return;
	}
	size_t val = 0;
	int clamped_max = 0;
	for (const char *p = s; *p; p++) {
		if (*p < '0' || *p > '9') {
			tls_surplus_note = "invalid (using default)";
			return;
		}
		unsigned d = (unsigned)(*p - '0');
		if (val > (STATIC_TLS_SURPLUS_MAX - d) / 10) {
			val = STATIC_TLS_SURPLUS_MAX;
			clamped_max = 1;
		} else {
			val = val * 10 + d;
		}
	}
	if (val < STATIC_TLS_SURPLUS) {
		val = STATIC_TLS_SURPLUS;
		tls_surplus_note = "clamped-min";
	} else if (clamped_max || val > STATIC_TLS_SURPLUS_MAX) {
		val = STATIC_TLS_SURPLUS_MAX;
		tls_surplus_note = "clamped-max";
	} else {
		tls_surplus_note = "applied";
	}
	val = (val + 15) & ~(size_t)15;
	if (val > STATIC_TLS_SURPLUS_MAX) val = STATIC_TLS_SURPLUS_MAX;
	static_tls_surplus = val;
}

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

static struct tls_slot app_tls_slot;
static struct tls_slot *tls_slots_head, *tls_slots_tail;
static struct tls_module *tls_tail;
static size_t tls_cnt, tls_offset, tls_align = MIN_TLS_ALIGN, dtv_installed_cnt;
static size_t static_tls_offset, static_tls_limit;
static volatile int sym_deps_lock[1];

static void add_sym_dep(struct dso *user, struct dso *provider)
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
	for (struct tls_slot *s = tls_slots_head; s; s = s->next)
		if (s->id == id) return s;
	return 0;
}

static void release_tls_slot(size_t id, size_t min_offset)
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

static size_t norm_tls_align(size_t a)
{
	size_t p = 1;
	if (!a) return 1;
	while (p < a && p <= SIZE_MAX / 2) p <<= 1;
	return p;
}
static pthread_mutex_t init_fini_lock;
static pthread_cond_t ctor_cond;
static struct dso *builtin_deps[2];
static struct dso *const no_deps[1];
static struct dso *builtin_ctor_queue[4];
static struct dso **main_ctor_queue;
static struct fdpic_loadmap *app_loadmap;
static struct fdpic_dummy_loadmap app_dummy_loadmap;

struct debug *_dl_debug_addr = (struct debug *)&_r_debug;

extern weak hidden char __ehdr_start[];

extern hidden int __malloc_replaced;

hidden void (*const __init_array_start)(void)=0, (*const __fini_array_start)(void)=0;

extern hidden void (*const __init_array_end)(void), (*const __fini_array_end)(void);

weak_alias(__init_array_start, __init_array_end);
weak_alias(__fini_array_start, __fini_array_end);

static int dl_strcmp(const char *l, const char *r)
{
	for (; *l==*r && *l; l++, r++);
	return *(unsigned char *)l - *(unsigned char *)r;
}
#define strcmp(l,r) dl_strcmp(l,r)

/* Compute load address for a virtual address in a given dso. */
#if DL_FDPIC
static void *laddr(const struct dso *p, size_t v)
{
	size_t j=0;
	if (!p->loadmap) return p->base + v;
	for (j=0; v-p->loadmap->segs[j].p_vaddr >= p->loadmap->segs[j].p_memsz; j++);
	return (void *)(v - p->loadmap->segs[j].p_vaddr + p->loadmap->segs[j].addr);
}
static void *laddr_pg(const struct dso *p, size_t v)
{
	size_t j=0;
	size_t pgsz = PAGE_SIZE;
	if (!p->loadmap) return p->base + v;
	for (j=0; ; j++) {
		size_t a = p->loadmap->segs[j].p_vaddr;
		size_t b = a + p->loadmap->segs[j].p_memsz;
		a &= -pgsz;
		b += pgsz-1;
		b &= -pgsz;
		if (v-a<b-a) break;
	}
	return (void *)(v - p->loadmap->segs[j].p_vaddr + p->loadmap->segs[j].addr);
}
static void (*fdbarrier(void *p))()
{
	void (*fd)();
	__asm__("" : "=r"(fd) : "0"(p));
	return fd;
}
#define fpaddr(p, v) fdbarrier((&(struct funcdesc){ \
	laddr(p, v), (p)->got }))
#else
#define laddr(p, v) (void *)((p)->base + (v))
#define laddr_pg(p, v) laddr(p, v)
#define fpaddr(p, v) ((void (*)())laddr(p, v))
#endif

static void decode_vec(size_t *v, size_t *a, size_t cnt)
{
	size_t i;
	for (i=0; i<cnt; i++) a[i] = 0;
	for (; v[0]; v+=2) if (v[0]-1<cnt-1) {
		if (v[0] < 8*sizeof(long))
			a[0] |= 1UL<<v[0];
		a[v[0]] = v[1];
	}
}

static int search_vec(size_t *v, size_t *r, size_t key)
{
	for (; v[0]!=key; v+=2)
		if (!v[0]) return 0;
	*r = v[1];
	return 1;
}

static uint32_t sysv_hash(const char *s0)
{
	const unsigned char *s = (void *)s0;
	uint_fast32_t h = 0;
	while (*s) {
		h = 16*h + *s++;
		h ^= h>>24 & 0xf0;
	}
	return h & 0xfffffff;
}

static uint32_t gnu_hash(const char *s0)
{
	const unsigned char *s = (void *)s0;
	uint_fast32_t h = 5381;
	for (; *s; s++)
		h += h*32 + *s;
	return h;
}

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

#define OK_TYPES (1<<STT_NOTYPE | 1<<STT_OBJECT | 1<<STT_FUNC | 1<<STT_COMMON | 1<<STT_TLS | 1<<STT_GNU_IFUNC)
#define OK_BINDS (1<<STB_GLOBAL | 1<<STB_WEAK | 1<<STB_GNU_UNIQUE)

#ifndef ARCH_SYM_REJECT_UND
#define ARCH_SYM_REJECT_UND(s) 0
#endif

static int sym_matches_elf(Sym *sym, int need_def)
{
	if (!sym->st_shndx)
		if (need_def || (sym->st_info&0xf) == STT_TLS
		    || ARCH_SYM_REJECT_UND(sym))
			return 0;
	if (!sym->st_value)
		if ((sym->st_info&0xf) != STT_TLS)
			return 0;
	if (!(1<<(sym->st_info&0xf) & OK_TYPES)) return 0;
	if (!(1<<(sym->st_info>>4) & OK_BINDS)) return 0;
	if ((sym->st_other & 3) == STV_HIDDEN || (sym->st_other & 3) == STV_INTERNAL)
		return 0;
	return 1;
}

static int symver_classify(struct dso *dso, size_t sym_idx, Sym *sym, const struct symver_req *req)
{
	if (!dso->versym) return 2;

	uint16_t raw = dso->versym[sym_idx];
	uint16_t ndx = raw & VERSYM_VERSION;
	int is_hidden = (raw & VERSYM_HIDDEN) != 0;

	if (ndx == VER_NDX_LOCAL || ndx >= VER_NDX_LORESERVE)
		return 0;

	if (req->mode == SYMVER_DLSYM) {
		if (ndx == VER_NDX_GLOBAL) return 2;
		return is_hidden ? 0 : 2;
	}

	if (req->mode == SYMVER_UNVER) {
		if (ndx == VER_NDX_GLOBAL || ndx == 2) return 2;
		return is_hidden ? 0 : 1;
	}

	if (ndx == VER_NDX_GLOBAL) {
		if (req->mode == SYMVER_DLVSYM) return 0;
		return (!req->is_hidden && !is_hidden) ? 1 : 0;
	}

	if (ndx >= dso->nverinfo || !dso->verinfo || !dso->verinfo[ndx].name)
		return 0;
	if (sym->st_shndx && !dso->verinfo[ndx].is_def
	    && (dso != app_dso || (sym->st_info & 0xf) != STT_OBJECT))
		return 0;
	if (dso->verinfo[ndx].hash != req->hash)
		return 0;
	if (strcmp(dso->verinfo[ndx].name, req->name))
		return 0;
	return 2;
}

static Sym *sysv_lookup(const char *s, uint32_t h, struct dso *dso, int need_def, const struct symver_req *req)
{
	size_t i;
	Sym *syms = dso->syms;
	Elf_Symndx *hashtab = dso->hashtab;
	char *strings = dso->strings;
	Sym *fallback = 0;
	size_t nfallback = 0;
	for (i=hashtab[2+h%hashtab[0]]; i; i=hashtab[2+hashtab[0]+i]) {
		if (strcmp(s, strings+syms[i].st_name))
			continue;
		if (!sym_matches_elf(syms+i, need_def))
			continue;
		int m = symver_classify(dso, i, syms+i, req);
		if (m == 2) return syms+i;
		if (m == 1) {
			if (!fallback) fallback = syms+i;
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
	uint32_t *buckets = hashtab + 4 + hashtab[2]*(sizeof(size_t)/4);
	uint32_t i = buckets[h1 % nbuckets];

	if (!i) return 0;

	uint32_t *hashval = buckets + nbuckets + (i - hashtab[1]);
	Sym *fallback = 0;
	size_t nfallback = 0;

	for (h1 |= 1; ; i++) {
		uint32_t h2 = *hashval++;
		if ((h1 == (h2|1))
		    && !strcmp(s, dso->strings + dso->syms[i].st_name)
		    && sym_matches_elf(dso->syms+i, need_def)) {
			int m = symver_classify(dso, i, dso->syms+i, req);
			if (ld_debug_mask & D_VERSIONS) {
			if (req->mode == SYMVER_EXACT || req->mode == SYMVER_DLVSYM)
				ld_dbg(D_VERSIONS, "versioned lookup %s (%s) in %s: %s",
					s, req->name ? req->name : "", dso->name,
					m == 2 ? "match" : (m == 1 ? "fallback" : "miss"));
		}
		if (m == 2) return dso->syms+i;
			if (m == 1) {
				if (!fallback) fallback = dso->syms+i;
				nfallback++;
			}
		}
		if (h2 & 1) break;
	}

	if (req->mode == SYMVER_UNVER)
		return nfallback == 1 ? fallback : 0;
	return fallback;
}

static Sym *gnu_lookup_filtered(uint32_t h1, uint32_t *hashtab, struct dso *dso, const char *s, uint32_t fofs, size_t fmask, int need_def, const struct symver_req *req)
{
	const size_t *bloomwords = (const void *)(hashtab+4);
	size_t f = bloomwords[fofs & (hashtab[2]-1)];
	if (!(f & fmask)) return 0;

	f >>= (h1 >> hashtab[3]) % (8 * sizeof f);
	if (!(f & 1)) return 0;

	return gnu_lookup(h1, hashtab, dso, s, need_def, req);
}

#define SYMVER_NUM(maj, min, pat) (((uint32_t)(maj) << 16) | ((uint32_t)(min) << 8) | (uint32_t)(pat))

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

static const char *map_versioned_libc_sym(const char *s, const struct symver_req *req)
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
	for (size_t i = 0; i < sizeof ver_map / sizeof *ver_map; i++) {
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

static Sym *lookup_dso_sym(struct dso *dso, const char *s, uint32_t *h, uint32_t gh, uint32_t gho, size_t ghm, int need_def, const struct symver_req *req)
{
	uint32_t *ght;
	uint32_t h_mapped = 0;
	if (dso == &ldso && (req->mode == SYMVER_EXACT || req->mode == SYMVER_DLVSYM)) {
		const char *mapped = map_versioned_libc_sym(s, req);
		if (mapped) {
			static const struct symver_req unreq = { .mode = SYMVER_UNVER };
			s = mapped;
			gh = gnu_hash(s);
			gho = gh / (8*sizeof(size_t));
			ghm = 1ul << gh % (8*sizeof(size_t));
			h = &h_mapped;
			req = &unreq;
		}
	}
	if ((ght = dso->ghashtab))
		return gnu_lookup_filtered(gh, ght, dso, s, gho, ghm, need_def, req);
	if (!*h) *h = sysv_hash(s);
	return sysv_lookup(s, *h, dso, need_def, req);
}

#if defined(__GNUC__)
__attribute__((always_inline))
#endif
static inline struct symdef find_sym_ver_skip(struct dso *dso, struct dso *skip, const char *s, int need_def, int use_deps, const struct symver_req *req)
{
	static const struct symver_req unreq = { .mode = SYMVER_UNVER };
	if (!req) req = &unreq;
	uint32_t h = 0, gh = gnu_hash(s), gho = gh / (8*sizeof(size_t));
	size_t ghm = 1ul << gh % (8*sizeof(size_t));
	struct symdef def = {0};
	struct dso **deps = use_deps ? dso->deps : 0;
	for (; dso; dso=use_deps ? *deps++ : dso->syms_next) {
		if (dso == skip) continue;
		Sym *sym = lookup_dso_sym(dso, s, &h, gh, gho, ghm, need_def, req);
		if (!sym) continue;
		def.sym = sym;
		def.dso = dso;
		break;
	}
	return def;
}

#if defined(__GNUC__)
__attribute__((always_inline))
#endif
static inline struct symdef find_sym_ver(struct dso *dso, const char *s, int need_def, int use_deps, const struct symver_req *req)
{
	return find_sym_ver_skip(dso, 0, s, need_def, use_deps, req);
}

static struct symdef find_sym_single(struct dso *dso, const char *s, int need_def, const struct symver_req *req)
{
	static const struct symver_req unreq = { .mode = SYMVER_UNVER };
	if (!req) req = &unreq;
	uint32_t h = 0, gh = gnu_hash(s), gho = gh / (8*sizeof(size_t));
	size_t ghm = 1ul << gh % (8*sizeof(size_t));
	Sym *sym = lookup_dso_sym(dso, s, &h, gh, gho, ghm, need_def, req);
	if (sym) return (struct symdef){ .sym = sym, .dso = dso };
	return (struct symdef){ 0 };
}

static struct symdef find_sym_ns_skip(Lmid_t nsid, struct dso *skip, const char *s, int need_def, const struct symver_req *req)
{
	struct symdef def = {0};
	if (dso_ns[nsid].syms_head)
		def = find_sym_ver_skip(dso_ns[nsid].syms_head, skip, s, need_def, 0, req);
	if (!def.sym && nsid > 0)
		def = find_sym_single(&ldso, s, need_def, req);
	return def;
}

static struct symdef find_sym_ns(Lmid_t nsid, const char *s, int need_def, const struct symver_req *req)
{
	return find_sym_ns_skip(nsid, 0, s, need_def, req);
}

static struct symdef find_sym_deep_next(struct dso *root, struct dso *caller, const char *s, const struct symver_req *req)
{
	uint32_t h = 0, gh = gnu_hash(s), gho = gh / (8*sizeof(size_t));
	size_t ghm = 1ul << gh % (8*sizeof(size_t));
	struct symdef def = {0};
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

	for (struct dso *d = dso_ns[root->nsid].syms_head; d; d = d->syms_next) {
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
		def = find_sym_single(&ldso, s, 0, req);
	return def;
}

static struct symdef find_sym(struct dso *dso, const char *s, int need_def)
{
	static const struct symver_req unreq = { .mode = SYMVER_UNVER };
	return find_sym_ver(dso, s, need_def, 0, &unreq);
}

static struct symdef get_lfs64(const char *name)
{
	const char *p;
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
		return find_sym_single(&ldso, "readdir_r", 1, 0);
	size_t l = strnlen(name, 18);
	if (l<2 || name[l-2]!='6' || name[l-1]!='4' || name[l])
		goto nomatch;
	for (p=lfs64_list; *p; p++) {
		if (!strncmp(name, p, l-2) && !p[l-2])
			return find_sym_single(&ldso, p, 1, 0);
		while (*p) p++;
	}
nomatch:
	return (struct symdef){ 0 };
}

static size_t audit_symbind(struct dso *ref, struct dso *def_dso, Sym *def_sym,
	size_t sym_val, const char *name, unsigned int initial_flags)
{
	if (!nauditors || !def_dso || !def_sym) return sym_val;
	if ((ref && ref->nsid >= DL_NS_MAX) || def_dso->nsid >= DL_NS_MAX)
		return sym_val;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return sym_val;

	int is_dlsym = (initial_flags & LA_SYMB_DLSYM) != 0;
	Sym sym_copy = *def_sym;
	sym_copy.st_value = sym_val;
	unsigned int ndx = (unsigned int)(def_sym - def_dso->syms);
	unsigned int flags = initial_flags;
	uintptr_t dummy_ref_cook = 0;

	for (size_t i = 0; i < nauditors; i++) {
		if (!auditors[i].active) continue;
#if UINTPTR_MAX > 0xffffffff
		if (!auditors[i].la_symbind64) continue;
#else
		if (!auditors[i].la_symbind32) continue;
#endif
		unsigned int ref_flg = ref ? ref->audit_flags[i] : 0;
		unsigned int def_flg = def_dso->audit_flags[i];
		if (is_dlsym) {
			if (!(ref_flg & LA_FLG_BINDFROM) && !(def_flg & LA_FLG_BINDTO))
				continue;
		} else {
			if (!ref || !(ref_flg & LA_FLG_BINDFROM) || !(def_flg & LA_FLG_BINDTO))
				continue;
		}
		uintptr_t *refcook = ref ? &ref->audit_cookie[i] : &dummy_ref_cook;
		uintptr_t *defcook = &def_dso->audit_cookie[i];
		self->audit_depth++;
#if UINTPTR_MAX > 0xffffffff
		uintptr_t ret = auditors[i].la_symbind64(
			(Elf64_Sym *)&sym_copy, ndx, refcook, defcook, &flags, name);
#else
		uintptr_t ret = auditors[i].la_symbind32(
			(Elf32_Sym *)&sym_copy, ndx, refcook, defcook, &flags, name);
#endif
		self->audit_depth--;
		if (ret != sym_copy.st_value) {
			flags |= LA_SYMB_ALTVALUE;
			sym_copy.st_value = ret;
		}
	}
	return (size_t)sym_copy.st_value;
}

static void do_relocs(struct dso *dso, size_t *rel, size_t rel_size, size_t stride, int pass, int *has_ifunc)
{
	unsigned char *base = dso->base;
	Sym *syms = dso->syms;
	char *strings = dso->strings;
	Sym *sym;
	const char *name;
	void *ctx;
	int type;
	int sym_index;
	struct symdef def;
	size_t *reloc_addr;
	size_t sym_val;
	size_t tls_val;
	size_t addend;
	int skip_relative = 0, reuse_addends = 0, save_slot = 0;

	if (dso == &ldso) {
		/* Only ldso's REL table needs addend saving/reuse. */
		if (rel == apply_addends_to)
			reuse_addends = 1;
		skip_relative = 1;
	}

	for (; rel_size; rel+=stride, rel_size-=stride*sizeof(size_t)) {
		if (skip_relative && IS_RELATIVE(rel[1], dso->syms)) continue;
		type = R_TYPE(rel[1]);
		if (type == REL_NONE) continue;
		reloc_addr = laddr(dso, rel[0]);

		if (stride > 2) {
			addend = rel[2];
		} else if (type==REL_GOT || type==REL_PLT|| type==REL_COPY) {
			addend = 0;
		} else if (reuse_addends) {
			/* Save original addend in stage 2 where the dso
			 * chain consists of just ldso; otherwise read back
			 * saved addend since the inline one was clobbered. */
			if (dso_ns[0].head == &ldso)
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
			if (ldd_mode) continue;
			void *impl = __call_ifunc_resolver((uintptr_t)laddr(dso, addend));
			if (!impl) {
				error("Error relocating %s: IRELATIVE resolver returned NULL",
					dso->name);
				if (runtime) longjmp(*rtld_fail, 1);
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
			if (ld_debug_mask & D_SYMBOLS)
				ld_dbg(D_SYMBOLS, "symbol=%s; lookup in scope of %s", name, dso->name);
			if (dso->versym) {
				uint16_t raw = dso->versym[sym_index];
				uint16_t ndx = raw & VERSYM_VERSION;
				if (ndx >= 2 && ndx < VER_NDX_LORESERVE && ndx < dso->nverinfo
				    && dso->verinfo && dso->verinfo[ndx].name) {
					req.mode = SYMVER_EXACT;
					req.name = dso->verinfo[ndx].name;
					req.hash = dso->verinfo[ndx].hash;
					req.is_hidden = (raw & VERSYM_HIDDEN) != 0;
				}
			}
			if ((sym->st_info>>4) == STB_LOCAL) {
				def = (struct symdef){ .dso = dso, .sym = sym };
			} else if (type == REL_COPY) {
				def = find_sym_ns_skip(dso->nsid, dso, name, 0, &req);
			} else if (dso->deep_scope) {
				def = find_sym_ver(dso->deep_scope, name, type==REL_PLT, 1, &req);
				if (!def.sym)
					def = find_sym_ns(dso->nsid, name, type==REL_PLT, &req);
			} else {
				def = find_sym_ns(dso->nsid, name, type==REL_PLT, &req);
			}
			if (!def.sym) def = get_lfs64(name);
			if (!def.sym && strcmp(name, "__dn_expand") == 0)
				def = find_sym_single(&ldso, "dn_expand", 1, 0);
#ifdef __i386__
			if (def.sym && def.dso == &ldso && req.mode == SYMVER_EXACT) {
				static const struct {
					const char *from;
					const char *to;
				} abi32_map[] = {
					{ "getrlimit", "__rlim32_getrlimit" },
					{ "setrlimit", "__rlim32_setrlimit" },
					{ "stat", "__abi32_stat" },
					{ "lstat", "__abi32_lstat" },
					{ "fstat", "__abi32_fstat" },
					{ "fstatat", "__abi32_fstatat" },
					{ "statfs", "__abi32_statfs" },
					{ "fstatfs", "__abi32_fstatfs" },
					{ "statvfs", "__abi32_statvfs" },
					{ "fstatvfs", "__abi32_fstatvfs" },
					{ "ftruncate", "__abi32_ftruncate" },
					{ "truncate", "__abi32_truncate" },
					{ "lseek", "__abi32_lseek" },
					{ "mmap", "__abi32_mmap" },
					{ "pread", "__abi32_pread" },
					{ "pwrite", "__abi32_pwrite" },
					{ "fseeko", "__abi32_fseeko" },
					{ "ftello", "__abi32_ftello" },
					{ "lockf", "__abi32_lockf" },
					{ "posix_fadvise", "__abi32_posix_fadvise" },
					{ "posix_fallocate", "__abi32_posix_fallocate" },
					{ "fallocate", "__abi32_fallocate" },
					{ "sendfile", "__abi32_sendfile" },
					{ "preadv", "__abi32_preadv" },
					{ "pwritev", "__abi32_pwritev" },
				};
				for (size_t k = 0; k < sizeof abi32_map / sizeof abi32_map[0]; k++) {
					if (strcmp(name, abi32_map[k].from) == 0) {
						def = find_sym_single(&ldso, abi32_map[k].to, 1, 0);
						break;
					}
				}
			}
#endif
			if (!def.sym && (sym->st_shndx != SHN_UNDEF
			    || sym->st_info>>4 != STB_WEAK)) {
				if (pass == 2) continue;
				if (dso->lazy && (type==REL_PLT || type==REL_GOT)) {
					dso->lazy[3*dso->lazy_cnt+0] = rel[0];
					dso->lazy[3*dso->lazy_cnt+1] = rel[1];
					dso->lazy[3*dso->lazy_cnt+2] = addend;
					dso->lazy_cnt++;
					continue;
				}
				error("Error relocating %s: %s: symbol not found",
					dso->name, name);
				if (runtime) longjmp(*rtld_fail, 1);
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
			if (def.dso != dso && def.dso != &ldso && !def.dso->relocated) {
				error("Error relocating %s: %s: IFUNC defined in unrelocated object %s",
					dso->name, name, def.dso->name);
				if (runtime) longjmp(*rtld_fail, 1);
				continue;
			}
			if (ldd_mode) continue;
			void *impl = __call_ifunc_resolver(
				(uintptr_t)laddr(def.dso, def.sym->st_value));
			if (!impl) {
				error("Error relocating %s: %s: IFUNC resolver returned NULL",
					dso->name, name);
				if (runtime) longjmp(*rtld_fail, 1);
				continue;
			}
			if (ld_debug_mask & D_RELOC)
				ld_dbg(D_RELOC, "IFUNC resolve %s in %s -> %p", name, dso->name, impl);
			sym_val = (size_t)impl;
			if (sym_index && def.sym && def.dso)
				sym_val = audit_symbind(dso, def.dso, def.sym, sym_val, name, 0);
			tls_val = 0;
			goto apply_reloc;
		}

		sym_val = def.sym ? (size_t)laddr(def.dso, def.sym->st_value) : 0;
		tls_val = def.sym ? def.sym->st_value : 0;
		if (runtime && sym_index && def.sym && def.dso && def.dso != dso)
			add_sym_dep(dso, def.dso);
		if (sym_index && def.sym && def.dso
		    && type != REL_DTPMOD && type != REL_DTPOFF
		    && type != REL_TPOFF && type != REL_TPOFF_NEG
		    && type != REL_TLSDESC)
			sym_val = audit_symbind(dso, def.dso, def.sym, sym_val, name, 0);
		if ((ld_debug_mask & D_BINDINGS) && def.sym && sym_index) {
			ld_dbg(D_BINDINGS, "binding file %s to %s: symbol `%s' (%p)",
				dso->name, def.dso->name, name, (void *)sym_val);
		}

		if ((type == REL_TPOFF || type == REL_TPOFF_NEG)
		    && (def.sym || !sym_index) && !def.dso->static_tls) {
			error("Error relocating %s: %s: initial-exec TLS "
				"resolves to dynamic definition in %s",
				dso->name, sym ? name : "(local)", def.dso->name);
			if (runtime) longjmp(*rtld_fail, 1);
			continue;
		}

apply_reloc:
		switch(type) {
		case REL_OFFSET:
			addend -= (size_t)reloc_addr;
		case REL_SYMBOLIC:
		case REL_GOT:
		case REL_PLT:
			*reloc_addr = sym_val + addend;
			break;
		case REL_USYMBOLIC:
			memcpy(reloc_addr, &(size_t){sym_val + addend}, sizeof(size_t));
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
			*(uint32_t *)reloc_addr = sym_val + addend
				- (size_t)reloc_addr;
			break;
		case REL_FUNCDESC:
			*reloc_addr = def.sym ? (size_t)(def.dso->funcdescs
				+ (def.sym - def.dso->syms)) : 0;
			break;
		case REL_FUNCDESC_VAL:
			if ((sym->st_info&0xf) == STT_SECTION) *reloc_addr += sym_val;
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
			if (stride<3) addend = reloc_addr[!TLSDESC_BACKWARDS];
			if (sym_index && !def.sym) {
				reloc_addr[0] = (size_t)__tlsdesc_static;
				reloc_addr[1] = addend;
			} else if (!def.dso->static_tls) {
				struct td_index *new = malloc(sizeof *new);
				if (!new) {
					error(
					"Error relocating %s: cannot allocate TLSDESC for %s",
					dso->name, sym ? name : "(local)" );
					longjmp(*rtld_fail, 1);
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
				reloc_addr[1] = tls_val - def.dso->tls.offset
					+ addend;
#endif
			}
			/* Some archs (32-bit ARM at least) invert the order of
			 * the descriptor members. Fix them up here. */
			if (TLSDESC_BACKWARDS) {
				size_t tmp = reloc_addr[0];
				reloc_addr[0] = reloc_addr[1];
				reloc_addr[1] = tmp;
			}
			break;
		default:
			error("Error relocating %s: unsupported relocation type %d",
				dso->name, type);
			if (runtime) longjmp(*rtld_fail, 1);
			continue;
		}
	}
}

static void do_relr_relocs(struct dso *dso, size_t *relr, size_t relr_size)
{
	if (dso == &ldso) return; /* self-relocation was done in _dlstart */
	unsigned char *base = dso->base;
	size_t *reloc_addr;
	for (; relr_size; relr++, relr_size-=sizeof(size_t))
		if ((relr[0]&1) == 0) {
			reloc_addr = laddr(dso, relr[0]);
			*reloc_addr++ += (size_t)base;
		} else {
			int i = 0;
			for (size_t bitmap=relr[0]; (bitmap>>=1); i++)
				if (bitmap&1)
					reloc_addr[i] += (size_t)base;
			reloc_addr += 8*sizeof(size_t)-1;
		}
}

static void redo_lazy_relocs()
{
	struct dso *p = lazy_head, *next;
	lazy_head = 0;
	for (; p; p=next) {
		next = p->lazy_next;
		size_t size = p->lazy_cnt*3*sizeof(size_t);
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
			p->lazy_next = lazy_head;
			lazy_head = p;
		} else {
			free(p->lazy);
			p->lazy = 0;
			p->lazy_next = 0;
		}
	}
}

/* A huge hack: to make up for the wastefulness of shared libraries
 * needing at least a page of dirty memory even if they have no global
 * data, we reclaim the gaps at the beginning and end of writable maps
 * and "donate" them to the heap. */

static void reclaim(struct dso *dso, size_t start, size_t end)
{
	if (start >= dso->relro_start && start < dso->relro_end) start = dso->relro_end;
	if (end   >= dso->relro_start && end   < dso->relro_end) end = dso->relro_start;
	if (start >= end) return;
	char *base = laddr_pg(dso, start);
	__malloc_donate(base, base+(end-start));
}

static void reclaim_gaps(struct dso *dso)
{
	Phdr *ph = dso->phdr;
	size_t phcnt = dso->phnum;

	for (; phcnt--; ph=(void *)((char *)ph+dso->phentsize)) {
		if (ph->p_type!=PT_LOAD) continue;
		if ((ph->p_flags&(PF_R|PF_W))!=(PF_R|PF_W)) continue;
		if (ph->p_memsz == 0) continue;
		reclaim(dso, ph->p_vaddr & -PAGE_SIZE, ph->p_vaddr);
		reclaim(dso, ph->p_vaddr+ph->p_memsz,
			ph->p_vaddr+ph->p_memsz+PAGE_SIZE-1 & -PAGE_SIZE);
	}
}

static ssize_t read_loop(int fd, void *p, size_t n)
{
	for (size_t i=0; i<n; ) {
		ssize_t l = read(fd, (char *)p+i, n-i);
		if (l<0) {
			if (errno==EINTR) continue;
			else return -1;
		}
		if (l==0) return i;
		i += l;
	}
	return n;
}

static void *mmap_fixed(void *p, size_t n, int prot, int flags, int fd, off_t off)
{
	static int no_map_fixed;
	char *q;
	if (!n) return p;
	if (!no_map_fixed) {
		q = mmap(p, n, prot, flags|MAP_FIXED, fd, off);
		if (!DL_NOMMU_SUPPORT || q != MAP_FAILED || errno != EINVAL)
			return q;
		no_map_fixed = 1;
	}
	/* Fallbacks for MAP_FIXED failure on NOMMU kernels. */
	if (flags & MAP_ANONYMOUS) {
		memset(p, 0, n);
		return p;
	}
	ssize_t r;
	if (lseek(fd, off, SEEK_SET) < 0) return MAP_FAILED;
	for (q=p; n; q+=r, off+=r, n-=r) {
		r = read(fd, q, n);
		if (r < 0 && errno != EINTR) return MAP_FAILED;
		if (!r) {
			memset(q, 0, n);
			break;
		}
	}
	return p;
}

static void unmap_library(struct dso *dso)
{
	if (dso->loadmap) {
		size_t i;
		for (i=0; i<dso->loadmap->nsegs; i++) {
			if (!dso->loadmap->segs[i].p_memsz)
				continue;
			munmap((void *)dso->loadmap->segs[i].addr,
				dso->loadmap->segs[i].p_memsz);
		}
		free(dso->loadmap);
	} else if (dso->map && dso->map_len) {
		munmap(dso->map, dso->map_len);
	}
}

static void *map_library(int fd, struct dso *dso)
{
	Ehdr buf[(896+sizeof(Ehdr))/sizeof(Ehdr)];
	void *allocated_buf=0;
	size_t phsize;
	size_t addr_min=SIZE_MAX, addr_max=0, map_len;
	size_t this_min, this_max;
	size_t nsegs = 0;
	off_t off_start;
	Ehdr *eh;
	Phdr *ph, *ph0;
	unsigned prot;
	unsigned char *map=MAP_FAILED, *base;
	size_t dyn=0;
	size_t tls_image=0;
	size_t i;
	struct stat st;

	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode))
		goto noexec;
	ssize_t l = read(fd, buf, sizeof buf);
	eh = buf;
	if (l<0) return 0;
	if (l<sizeof *eh
	 || memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0
	 || eh->e_ident[EI_CLASS] != (sizeof(void *) == 8 ? ELFCLASS64 : ELFCLASS32)
	 || eh->e_ident[EI_DATA] != (__BYTE_ORDER == __LITTLE_ENDIAN ? ELFDATA2LSB : ELFDATA2MSB)
#ifdef __x86_64__
#ifndef __ILP32__
	 || eh->e_machine != EM_X86_64
#endif
#elif defined(__aarch64__)
	 || eh->e_machine != EM_AARCH64
#elif defined(__i386__)
	 || eh->e_machine != EM_386
#elif defined(__riscv)
	 || eh->e_machine != EM_RISCV
#endif
	 || (eh->e_type != ET_DYN && eh->e_type != ET_EXEC)
	 || eh->e_phentsize < sizeof(Phdr)
	 || !eh->e_phnum)
		goto noexec;
	phsize = eh->e_phentsize * eh->e_phnum;
	if (phsize > sizeof buf - sizeof *eh) {
		allocated_buf = malloc(phsize);
		if (!allocated_buf) return 0;
		l = pread(fd, allocated_buf, phsize, eh->e_phoff);
		if (l < 0) goto error;
		if (l != phsize) goto noexec;
		ph = ph0 = allocated_buf;
	} else if (eh->e_phoff + phsize > l) {
		l = pread(fd, buf+1, phsize, eh->e_phoff);
		if (l < 0) goto error;
		if (l != phsize) goto noexec;
		ph = ph0 = (void *)(buf + 1);
	} else {
		ph = ph0 = (void *)((char *)buf + eh->e_phoff);
	}
	for (i=eh->e_phnum; i; i--, ph=(void *)((char *)ph+eh->e_phentsize)) {
		if (ph->p_type == PT_DYNAMIC) {
			dyn = ph->p_vaddr;
		} else if (ph->p_type == PT_TLS) {
			tls_image = ph->p_vaddr;
			dso->tls.align = norm_tls_align(ph->p_align);
			dso->tls.len = ph->p_filesz;
			dso->tls.size = ph->p_memsz;
		} else if (ph->p_type == PT_GNU_RELRO) {
			dso->relro_start = ph->p_vaddr & -PAGE_SIZE;
			dso->relro_end = (ph->p_vaddr + ph->p_memsz) & -PAGE_SIZE;
		} else if (ph->p_type == PT_GNU_STACK) {
			if (!runtime && ph->p_memsz > __default_stacksize) {
				__default_stacksize =
					ph->p_memsz < DEFAULT_STACK_MAX ?
					ph->p_memsz : DEFAULT_STACK_MAX;
			}
		}
		if (ph->p_type != PT_LOAD) continue;
		nsegs++;
		if (ph->p_vaddr < addr_min) {
			addr_min = ph->p_vaddr;
			off_start = ph->p_offset;
			prot = (((ph->p_flags&PF_R) ? PROT_READ : 0) |
				((ph->p_flags&PF_W) ? PROT_WRITE: 0) |
				((ph->p_flags&PF_X) ? PROT_EXEC : 0));
		}
		if (ph->p_vaddr+ph->p_memsz > addr_max) {
			addr_max = ph->p_vaddr+ph->p_memsz;
		}
	}
	if (!dyn) goto noexec;
	if (DL_FDPIC && !(eh->e_flags & FDPIC_CONSTDISP_FLAG)) {
		dso->loadmap = calloc(1, sizeof *dso->loadmap
			+ nsegs * sizeof *dso->loadmap->segs);
		if (!dso->loadmap) goto error;
		dso->loadmap->nsegs = nsegs;
		for (ph=ph0, i=0; i<nsegs; ph=(void *)((char *)ph+eh->e_phentsize)) {
			if (ph->p_type != PT_LOAD) continue;
			prot = (((ph->p_flags&PF_R) ? PROT_READ : 0) |
				((ph->p_flags&PF_W) ? PROT_WRITE: 0) |
				((ph->p_flags&PF_X) ? PROT_EXEC : 0));
			map = mmap(0, ph->p_memsz + (ph->p_vaddr & PAGE_SIZE-1),
				prot, MAP_PRIVATE,
				fd, ph->p_offset & -PAGE_SIZE);
			if (map == MAP_FAILED) {
				unmap_library(dso);
				goto error;
			}
			dso->loadmap->segs[i].addr = (size_t)map +
				(ph->p_vaddr & PAGE_SIZE-1);
			dso->loadmap->segs[i].p_vaddr = ph->p_vaddr;
			dso->loadmap->segs[i].p_memsz = ph->p_memsz;
			i++;
			if (prot & PROT_WRITE) {
				size_t brk = (ph->p_vaddr & PAGE_SIZE-1)
					+ ph->p_filesz;
				size_t pgbrk = brk + PAGE_SIZE-1 & -PAGE_SIZE;
				size_t pgend = brk + ph->p_memsz - ph->p_filesz
					+ PAGE_SIZE-1 & -PAGE_SIZE;
				if (pgend > pgbrk && mmap_fixed(map+pgbrk,
					pgend-pgbrk, prot,
					MAP_PRIVATE|MAP_FIXED|MAP_ANONYMOUS,
					-1, off_start) == MAP_FAILED)
					goto error;
				memset(map + brk, 0, pgbrk-brk);
			}
		}
		map = (void *)dso->loadmap->segs[0].addr;
		map_len = 0;
		goto done_mapping;
	}
	addr_max += PAGE_SIZE-1;
	addr_max &= -PAGE_SIZE;
	addr_min &= -PAGE_SIZE;
	off_start &= -PAGE_SIZE;
	map_len = addr_max - addr_min + off_start;
	/* The first time, we map too much, possibly even more than
	 * the length of the file. This is okay because we will not
	 * use the invalid part; we just need to reserve the right
	 * amount of virtual address space to map over later. */
	map = DL_NOMMU_SUPPORT
		? mmap((void *)addr_min, map_len, PROT_READ|PROT_WRITE|PROT_EXEC,
			MAP_PRIVATE|MAP_ANONYMOUS, -1, 0)
		: mmap((void *)addr_min, map_len, prot,
			MAP_PRIVATE, fd, off_start);
	if (map==MAP_FAILED) goto error;
	dso->map = map;
	dso->map_len = map_len;
	/* If the loaded file is not relocatable and the requested address is
	 * not available, then the load operation must fail. */
	if (eh->e_type != ET_DYN && addr_min && map!=(void *)addr_min) {
		errno = EBUSY;
		goto error;
	}
	base = map - addr_min;
	dso->phdr = 0;
	dso->phnum = 0;
	for (ph=ph0, i=eh->e_phnum; i; i--, ph=(void *)((char *)ph+eh->e_phentsize)) {
		if (ph->p_type != PT_LOAD) continue;
		/* Check if the programs headers are in this load segment, and
		 * if so, record the address for use by dl_iterate_phdr. */
		if (!dso->phdr && eh->e_phoff >= ph->p_offset
		    && eh->e_phoff+phsize <= ph->p_offset+ph->p_filesz) {
			dso->phdr = (void *)(base + ph->p_vaddr
				+ (eh->e_phoff-ph->p_offset));
			dso->phnum = eh->e_phnum;
			dso->phentsize = eh->e_phentsize;
		}
		this_min = ph->p_vaddr & -PAGE_SIZE;
		this_max = ph->p_vaddr+ph->p_memsz+PAGE_SIZE-1 & -PAGE_SIZE;
		off_start = ph->p_offset & -PAGE_SIZE;
		prot = (((ph->p_flags&PF_R) ? PROT_READ : 0) |
			((ph->p_flags&PF_W) ? PROT_WRITE: 0) |
			((ph->p_flags&PF_X) ? PROT_EXEC : 0));
		/* Reuse the existing mapping for the lowest-address LOAD */
		if ((ph->p_vaddr & -PAGE_SIZE) != addr_min || DL_NOMMU_SUPPORT)
			if (mmap_fixed(base+this_min, this_max-this_min, prot, MAP_PRIVATE|MAP_FIXED, fd, off_start) == MAP_FAILED)
				goto error;
		if (ph->p_memsz > ph->p_filesz && (ph->p_flags&PF_W)) {
			size_t brk = (size_t)base+ph->p_vaddr+ph->p_filesz;
			size_t pgbrk = brk+PAGE_SIZE-1 & -PAGE_SIZE;
			memset((void *)brk, 0, pgbrk-brk & PAGE_SIZE-1);
			if (pgbrk-(size_t)base < this_max && mmap_fixed((void *)pgbrk, (size_t)base+this_max-pgbrk, prot, MAP_PRIVATE|MAP_FIXED|MAP_ANONYMOUS, -1, 0) == MAP_FAILED)
				goto error;
		}
	}
	for (i=0; ((size_t *)(base+dyn))[i]; i+=2)
		if (((size_t *)(base+dyn))[i]==DT_TEXTREL) {
			if (mprotect(map, map_len, PROT_READ|PROT_WRITE|PROT_EXEC)
			    && errno != ENOSYS)
				goto error;
			break;
		}
done_mapping:
	dso->base = base;
	dso->dynv = laddr(dso, dyn);
	if (dso->tls.size) dso->tls.image = laddr(dso, tls_image);
	free(allocated_buf);
	return map;
noexec:
	errno = ENOEXEC;
error:
	if (map!=MAP_FAILED) unmap_library(dso);
	free(allocated_buf);
	return 0;
}

static int elf_fd_matches_arch(int fd)
{
	struct stat st;
	Ehdr eh;

	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode))
		return 0;
	if (pread(fd, &eh, sizeof eh, 0) != (ssize_t)sizeof eh)
		return 0;
	if (memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0
	    || eh.e_ident[EI_CLASS] != (sizeof(void *) == 8 ? ELFCLASS64 : ELFCLASS32)
	    || eh.e_ident[EI_DATA] != (__BYTE_ORDER == __LITTLE_ENDIAN ? ELFDATA2LSB : ELFDATA2MSB)
	    || (eh.e_type != ET_DYN && eh.e_type != ET_EXEC))
		return 0;
#ifdef __x86_64__
	if (eh.e_machine != EM_X86_64) return 0;
#elif defined(__aarch64__)
	if (eh.e_machine != EM_AARCH64) return 0;
#elif defined(__i386__)
	if (eh.e_machine != EM_386) return 0;
#elif defined(__riscv)
	if (eh.e_machine != EM_RISCV) return 0;
#endif
	return 1;
}

static int path_open(const char *name, const char *s, char *buf, size_t buf_size)
{
	size_t l;
	int fd;
	for (;;) {
		s += strspn(s, ":\n");
		l = strcspn(s, ":\n");
		if (l-1 >= INT_MAX) return -1;
		if (snprintf(buf, buf_size, "%.*s/%s", (int)l, s, name) < buf_size) {
			if ((fd = open(buf, O_RDONLY|O_CLOEXEC)) >= 0) {
				if (elf_fd_matches_arch(fd))
					return fd;
				close(fd);
			} else switch (errno) {
			case ENOENT:
			case ENOTDIR:
			case EACCES:
			case ENAMETOOLONG:
				break;
			default:
				/* Any negative value but -1 will inhibit
				 * further path search. */
				return -2;
			}
		}
		s += l;
	}
}

static int resolve_dso_origin(struct dso *p, const char **out_orig, size_t *out_len, char *buf, size_t buf_size)
{
	const char *origin, *t;
	size_t l;

	if (p->kernel_mapped) {
		/* $ORIGIN searches cannot be performed for the main program
		 * when it is suid/sgid/AT_SECURE. This is because the
		 * pathname is under the control of the caller of execve.
		 * For libraries, however, $ORIGIN can be processed safely
		 * since the library's pathname came from a trusted source
		 * (either system paths or a call to dlopen). */
		if (libc.secure)
			return 0;
		ssize_t r = readlink("/proc/self/exe", buf, buf_size);
		if (r == -1) switch (errno) {
		case ENOENT:
		case ENOTDIR:
		case EACCES:
			return 0;
		default:
			return -1;
		}
		if ((size_t)r >= buf_size)
			return 0;
		buf[r] = 0;
		origin = buf;
	} else {
		origin = p->name;
	}
	t = strrchr(origin, '/');
	if (t) {
		l = t-origin;
	} else {
		/* Normally p->name will always be an absolute or relative
		 * pathname containing at least one '/' character, but in the
		 * case where ldso was invoked as a command to execute a
		 * program in the working directory, app.name may not. Fix. */
		origin = ".";
		l = 1;
	}
	/* Disallow non-absolute origins for suid/sgid/AT_SECURE. */
	if (libc.secure && *origin != '/')
		return 0;
	*out_orig = origin;
	*out_len = l;
	return 1;
}

static int expand_origin_str(struct dso *p, const char *src, char **heap_out, char *stack_out, size_t stack_sz, char *tmp_buf, size_t tmp_sz)
{
	size_t n = 0, l = 0, need;
	const char *s = src, *t, *origin;
	char *d;

	while ((t=strchr(s, '$'))) {
		if (strncmp(t, "$ORIGIN", 7) && strncmp(t, "${ORIGIN}", 9))
			return 0;
		s = t+1;
		n++;
	}
	if (!n || n > SSIZE_MAX/PATH_MAX)
		return 0;
	int ok = resolve_dso_origin(p, &origin, &l, tmp_buf, tmp_sz);
	if (ok <= 0)
		return ok;
	need = strlen(src) + n*l + 1;
	if (heap_out) {
		d = malloc(need);
		if (!d) return -1;
		*heap_out = d;
	} else {
		if (need > stack_sz) return 0;
		d = stack_out;
	}
	s = src;
	while ((t=strchr(s, '$'))) {
		memcpy(d, s, t-s);
		d += t-s;
		memcpy(d, origin, l);
		d += l;
		/* It was determined previously that the '$' is followed
		 * either by "ORIGIN" or "{ORIGIN}". */
		s = t + 7 + 2*(t[1]=='{');
	}
	strcpy(d, s);
	return 1;
}

static int fixup_rpath(struct dso *p, char *buf, size_t buf_size)
{
	if (p->rpath || !p->rpath_orig) return 0;
	if (!strchr(p->rpath_orig, '$')) {
		p->rpath = p->rpath_orig;
		return 0;
	}
	return expand_origin_str(p, p->rpath_orig, &p->rpath, 0, 0, buf, buf_size) < 0 ? -1 : 0;
}

static const char *ver_str(const struct dso *p, uint32_t off)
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

static void decode_dyn(struct dso *p)
{
	size_t dyn[DYN_CNT];
	decode_vec(p->dynv, dyn, DYN_CNT);
	p->syms = laddr(p, dyn[DT_SYMTAB]);
	p->strings = laddr(p, dyn[DT_STRTAB]);
	p->strsz = (dyn[0]&(1<<DT_STRSZ)) ? dyn[DT_STRSZ] : 0;
	if (dyn[0]&(1<<DT_HASH))
		p->hashtab = laddr(p, dyn[DT_HASH]);
	if (dyn[0]&(1<<DT_SONAME))
		p->soname = ver_str(p, dyn[DT_SONAME]);
	if (dyn[0]&(1<<DT_RPATH))
		p->rpath_orig = p->strings + dyn[DT_RPATH];
	if (dyn[0]&(1<<DT_RUNPATH)) {
		p->rpath_orig = p->strings + dyn[DT_RUNPATH];
		p->has_runpath = 1;
	}
	if (dyn[0]&(1<<DT_PLTGOT))
		p->got = laddr(p, dyn[DT_PLTGOT]);
	p->flags = (dyn[0]&(1<<DT_FLAGS)) ? dyn[DT_FLAGS] : 0;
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

static int ver_ptr_ok(const struct dso *p, const void *ptr, size_t sz)
{
	if (!ptr || ((uintptr_t)ptr & 3)) return 0;
	if (!DL_FDPIC && p->map_len) {
		uintptr_t off = (uintptr_t)ptr - (uintptr_t)p->map;
		if (off >= p->map_len || p->map_len - off < sz)
			return 0;
	}
	return 1;
}

static const void *ver_step(const struct dso *p, const void *cur, uint32_t delta, size_t min_delta, size_t elem_sz)
{
	if (!delta) return 0;
	if ((delta & 3) || delta < min_delta) return (const void *)-1;
	uintptr_t next = (uintptr_t)cur + delta;
	if (next <= (uintptr_t)cur) return (const void *)-1;
	if (!ver_ptr_ok(p, (const void *)next, elem_sz)) return (const void *)-1;
	return (const void *)next;
}

static void parse_versions(struct dso *p)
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
				const Verdaux *vda = ver_step(p, vd, vd->vd_aux, sizeof *vd, sizeof *vda);
				if (!vda || vda == (const void *)-1) goto bad;
				for (size_t j = 0; j < vd->vd_cnt; j++) {
					if (!ver_str(p, vda->vda_name)) goto bad;
					if (j + 1 < vd->vd_cnt) {
						vda = ver_step(p, vda, vda->vda_next, sizeof *vda, sizeof *vda);
						if (!vda || vda == (const void *)-1) goto bad;
					}
				}
			}
			if (!(vd->vd_flags & VER_FLG_BASE)) {
				uint16_t ndx = vd->vd_ndx & VERSYM_VERSION;
				if (ndx >= 2 && ndx < VER_NDX_LORESERVE && ndx > max_ndx)
					max_ndx = ndx;
			}
			if (!vd->vd_next) break;
			vd = ver_step(p, vd, vd->vd_next, sizeof *vd, sizeof *vd);
			if (vd == (const void *)-1) goto bad;
		}
	}

	if (do_need) {
		const Verneed *vn = p->verneed;
		if (!ver_ptr_ok(p, vn, sizeof *vn)) goto bad;
		for (size_t i = 0; !p->has_verneednum || i < p->verneednum; i++) {
			if (vn->vn_version != VER_NEED_CURRENT) goto bad;
			if (!ver_str(p, vn->vn_file)) goto bad;
			if (vn->vn_cnt > 0) {
				const Vernaux *vna = ver_step(p, vn, vn->vn_aux, sizeof *vn, sizeof *vna);
				if (!vna || vna == (const void *)-1) goto bad;
				for (size_t j = 0; j < vn->vn_cnt; j++) {
					if (!ver_str(p, vna->vna_name)) goto bad;
					uint16_t ndx = vna->vna_other & VERSYM_VERSION;
					if (ndx >= 2 && ndx < VER_NDX_LORESERVE && ndx > max_ndx)
						max_ndx = ndx;
					if (j + 1 < vn->vn_cnt) {
						vna = ver_step(p, vna, vna->vna_next, sizeof *vna, sizeof *vna);
						if (!vna || vna == (const void *)-1) goto bad;
					}
				}
			}
			if (!vn->vn_next) break;
			vn = ver_step(p, vn, vn->vn_next, sizeof *vn, sizeof *vn);
			if (vn == (const void *)-1) goto bad;
		}
	}

	if (max_ndx < 2) return;

	p->verinfo = calloc(max_ndx + 1, sizeof *p->verinfo);
	if (!p->verinfo) {
		error("Error allocating symbol version table for %s", p->name);
		if (runtime) longjmp(*rtld_fail, 1);
		return;
	}
	p->nverinfo = max_ndx + 1;

	if (do_def) {
		const Verdef *vd = p->verdef;
		for (size_t i = 0; !p->has_verdefnum || i < p->verdefnum; i++) {
			if (!(vd->vd_flags & VER_FLG_BASE)) {
				uint16_t ndx = vd->vd_ndx & VERSYM_VERSION;
				if (ndx >= 2 && ndx < p->nverinfo) {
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
					if (ndx >= 2 && ndx < p->nverinfo) {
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
	error("Error parsing symbol version tables for %s", p->name);
	if (runtime) longjmp(*rtld_fail, 1);
}

static int match_self_lib(const char *name)
{
	static const char *const core_libs[] = {
		"c", "pthread", "rt", "m", "dl", "util", "xnet", "resolv", "anl", "mvec"
	};
	static const char *const ld_names[] = {
		"ld-linux-x86-64.so.2",
		"ld-linux-aarch64.so.1",
		"ld-linux.so.2",
		"ld-linux-armhf.so.3",
	};

	if (!name || !*name) return -1;
	if (!strcmp(name, ldso.name) || (ldso.shortname && !strcmp(name, ldso.shortname)))
		return 15;

	const char *slash = strrchr(name, '/');
	const char *base = slash ? slash + 1 : name;

	if (base[0] == 'l' && base[1] == 'i' && base[2] == 'b') {
		for (size_t i = 0; i < sizeof core_libs / sizeof core_libs[0]; i++) {
			if (slash && i < 7) continue;
			size_t len = strlen(core_libs[i]);
			if (strncmp(base + 3, core_libs[i], len) == 0) {
				const char *tail = base + 3 + len;
				if (strcmp(tail, ".so") == 0 || (strncmp(tail, ".so.", 4) == 0 && tail[4]))
					return (int)i;
			}
		}
	}

	for (size_t i = 0; i < sizeof ld_names / sizeof ld_names[0]; i++) {
		if (strcmp(base, ld_names[i]) == 0)
			return (int)(10 + i);
	}

	if (strcmp(base, "liblovelibc.so") == 0)
		return 0;

	if (strncmp(base, "ld-lovelibc-", 12) == 0) {
		size_t blen = strlen(base);
		if (blen >= 18 && strcmp(base + blen - 5, ".so.1") == 0)
			return 15;
	}

	if (strncmp(base, "ld-musl-", 8) == 0) {
		size_t blen = strlen(base);
		if (blen >= 14 && strcmp(base + blen - 5, ".so.1") == 0)
			return 14;
	}

	return -1;
}

static int is_reserved_lib(const char *name)
{
	return match_self_lib(name) >= 0;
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
	for (struct dso *d = dso_ns[nsid].head; d; d = d->next) {
		if (dso_matches_name(d, vn_file))
			return d;
	}
	if (dso_matches_name(&ldso, vn_file) || is_reserved_lib(vn_file))
		return &ldso;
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

static void check_verneed(struct dso *p)
{
	if (p->ver_checked) return;
	p->ver_checked = 1;
	if (!p->verneed || (p->has_verneednum && p->verneednum == 0) || !p->strings)
		return;
	if (ld_debug_mask & D_VERSIONS)
		ld_dbg(D_VERSIONS, "checking version needs for %s", p->name);

	const Verneed *vn = p->verneed;
	for (size_t i = 0; !p->has_verneednum || i < p->verneednum; i++) {
		const char *vn_file = p->strings + vn->vn_file;
		struct dso *dep = find_verneed_dep(p, vn_file);
		if (!dep && ldd_mode) goto next_vn;
		if (dep && (!dep->verdef || (dep->has_verdefnum && dep->verdefnum == 0)))
			goto next_vn;

		if (vn->vn_cnt > 0) {
			const Vernaux *vna = (const Vernaux *)((const char *)vn + vn->vn_aux);
			for (size_t j = 0; j < vn->vn_cnt; j++) {
				const char *vna_name = p->strings + vna->vna_name;
				if ((!dep || !has_verdef(dep, vna->vna_hash, vna_name))
				    && !(vna->vna_flags & VER_FLG_WEAK)) {
					error("Error loading shared library %s: version '%s' not found (required by %s)",
						vn_file, vna_name, p->name);
					if (runtime) longjmp(*rtld_fail, 1);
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

static size_t count_syms(struct dso *p)
{
	if (p->hashtab) return p->hashtab[1];

	size_t nsym, i;
	uint32_t *buckets = p->ghashtab + 4 + (p->ghashtab[2]*sizeof(size_t)/4);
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

static void *dl_mmap(size_t n)
{
	void *p;
	int prot = PROT_READ|PROT_WRITE, flags = MAP_ANONYMOUS|MAP_PRIVATE;
#ifdef SYS_mmap2
	p = (void *)__syscall(SYS_mmap2, 0, n, prot, flags, -1, 0);
#else
	p = (void *)__syscall(SYS_mmap, 0, n, prot, flags, -1, 0);
#endif
	return (unsigned long)p > -4096UL ? 0 : p;
}

static void makefuncdescs(struct dso *p)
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
		if (!runtime) a_crash();
		error("Error allocating function descriptors for %s", p->name);
		longjmp(*rtld_fail, 1);
	}
	for (i=0; i<nsym; i++) {
		if ((p->syms[i].st_info&0xf)==STT_FUNC && p->syms[i].st_shndx) {
			p->funcdescs[i].addr = laddr(p, p->syms[i].st_value);
			p->funcdescs[i].got = p->got;
		} else {
			p->funcdescs[i].addr = 0;
			p->funcdescs[i].got = 0;
		}
	}
}

static void ensure_sys_path(void)
{
	struct stat st;
	if (sys_path) return;
	char *prefix = 0;
	size_t prefix_len = 0;
	if (ldso.name[0]=='/') {
		char *s, *t, *z;
		for (s=t=z=ldso.name; *s; s++)
			if (*s=='/') z=t, t=s;
		prefix_len = z-ldso.name;
		if (prefix_len < PATH_MAX)
			prefix = ldso.name;
	}
	if (!prefix) {
		prefix = "";
		prefix_len = 0;
	}
	const char *ldbase = strrchr(ldso.name, '/');
	ldbase = ldbase ? ldbase + 1 : ldso.name;
	int use_musl_path = strncmp(ldbase, "ld-musl-", 8) == 0;
	char etc_ldso_path[prefix_len + 1
		+ sizeof "/etc/ld-lovelibc-" LDSO_ARCH ".path"];
	snprintf(etc_ldso_path, sizeof etc_ldso_path,
		"%.*s/etc/%s-" LDSO_ARCH ".path",
		(int)prefix_len, prefix,
		use_musl_path ? "ld-musl" : "ld-lovelibc");
	int fd = open(etc_ldso_path, O_RDONLY|O_CLOEXEC);
	if (fd>=0) {
		size_t n = 0;
		if (!fstat(fd, &st)) n = st.st_size;
		if ((sys_path = malloc(n+1)))
			sys_path[n] = 0;
		if (!sys_path || read_loop(fd, sys_path, n)<0) {
			free(sys_path);
			sys_path = "";
		} else {
			sys_path_custom = 1;
		}
		close(fd);
	} else if (errno != ENOENT) {
		sys_path = "";
	}
	if (!sys_path) sys_path = (char *)default_sys_path;
}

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
#define LDCACHE_ARCH_FLAG -1
#define LDCACHE_ELF_CLASS (sizeof(void *) == 8 ? ELFCLASS64 : ELFCLASS32)
#endif

static const unsigned char ldcache_magic_new[20] = {
	0x67, 0x6c, 0x69, 0x62, 0x63, 0x2d, 0x6c, 0x64, 0x2e, 0x73,
	0x6f, 0x2e, 0x63, 0x61, 0x63, 0x68, 0x65, 0x31, 0x2e, 0x31
};
static const char ldcache_magic_old[11] = "ld.so-1.7.0";

static struct {
	const unsigned char *map;
	size_t size;
	dev_t dev;
	ino_t ino;
	time_t mtime_sec;
	long mtime_nsec;
	int valid;
	int is_new;
	size_t table_off;
	size_t str_base;
	size_t str_origin;
	uint32_t nlibs;
} ldcache;

static uint32_t ldcache_u32(const unsigned char *p)
{
	uint32_t v;
	memcpy(&v, p, sizeof v);
	return v;
}

static uint64_t ldcache_u64(const unsigned char *p)
{
	uint64_t v;
	memcpy(&v, p, sizeof v);
	return v;
}

static int ldcache_validate_new(const unsigned char *base, size_t fsz, size_t new_off)
{
	uint32_t nlibs;
	unsigned end_bits;

	if (new_off > fsz || fsz - new_off < 48)
		return 0;
	if (memcmp(base + new_off, ldcache_magic_new, sizeof ldcache_magic_new) != 0)
		return 0;
	end_bits = base[new_off + 28] & 3U;
	if (end_bits == 1)
		return 0;
#if __BYTE_ORDER == __LITTLE_ENDIAN
	if (end_bits == 3)
		return 0;
#elif __BYTE_ORDER == __BIG_ENDIAN
	if (end_bits == 2)
		return 0;
#endif
	nlibs = ldcache_u32(base + new_off + 20);
	if ((fsz - (new_off + 48)) / 24 < nlibs)
		return 0;

	ldcache.is_new = 1;
	ldcache.table_off = new_off + 48;
	ldcache.str_base = new_off + 48 + (size_t)nlibs * 24;
	ldcache.str_origin = new_off;
	ldcache.nlibs = nlibs;
	ldcache.valid = 1;
	return 1;
}

static void ldcache_reset(void)
{
	if (ldcache.map)
		munmap((void *)ldcache.map, ldcache.size);
	memset(&ldcache, 0, sizeof ldcache);
}

static int ldcache_refresh(void)
{
	struct stat st, fst;
	void *m;
	size_t fsz;
	int cfd;

	if (stat("/etc/ld.so.cache", &st) < 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
		ldcache_reset();
		return 0;
	}
	if (ldcache.map && ldcache.dev == st.st_dev && ldcache.ino == st.st_ino
	    && ldcache.size == (size_t)st.st_size
	    && ldcache.mtime_sec == st.st_mtim.tv_sec
	    && ldcache.mtime_nsec == st.st_mtim.tv_nsec)
		return ldcache.valid;

	ldcache_reset();
	if ((uintmax_t)st.st_size > SIZE_MAX)
		return 0;
	cfd = open("/etc/ld.so.cache", O_RDONLY | O_CLOEXEC);
	if (cfd < 0)
		return 0;
	if (fstat(cfd, &fst) < 0 || !S_ISREG(fst.st_mode)
	    || fst.st_size <= 0 || (uintmax_t)fst.st_size > SIZE_MAX) {
		close(cfd);
		return 0;
	}
	fsz = (size_t)fst.st_size;
	m = mmap(0, fsz, PROT_READ, MAP_PRIVATE, cfd, 0);
	close(cfd);
	if (m == MAP_FAILED)
		return 0;

	ldcache.map = m;
	ldcache.size = fsz;
	ldcache.dev = fst.st_dev;
	ldcache.ino = fst.st_ino;
	ldcache.mtime_sec = fst.st_mtim.tv_sec;
	ldcache.mtime_nsec = fst.st_mtim.tv_nsec;

	if (fsz >= 48 && memcmp(ldcache.map, ldcache_magic_new, sizeof ldcache_magic_new) == 0) {
		ldcache_validate_new(ldcache.map, fsz, 0);
		return ldcache.valid;
	}
	if (fsz >= 16 && memcmp(ldcache.map, ldcache_magic_old, sizeof ldcache_magic_old) == 0) {
		uint32_t old_nlibs = ldcache_u32(ldcache.map + 12);
		size_t old_end, new_off;
		if ((fsz - 16) / 12 < old_nlibs)
			return 0;
		old_end = 16 + (size_t)old_nlibs * 12;
		new_off = (old_end + 7) & ~(size_t)7;
		if (ldcache_validate_new(ldcache.map, fsz, new_off))
			return 1;
		ldcache.is_new = 0;
		ldcache.table_off = 16;
		ldcache.str_base = old_end;
		ldcache.str_origin = old_end;
		ldcache.nlibs = old_nlibs;
		ldcache.valid = 1;
		return 1;
	}
	return 0;
}

static const char *ldcache_str(uint32_t off)
{
	size_t abs_off;
	const char *s;

	if ((size_t)off > ldcache.size - ldcache.str_origin)
		return 0;
	abs_off = ldcache.str_origin + (size_t)off;
	if (abs_off < ldcache.str_base || abs_off >= ldcache.size)
		return 0;
	s = (const char *)(ldcache.map + abs_off);
	if (!memchr(s, '\0', ldcache.size - abs_off))
		return 0;
	return s;
}

static int cache_open(const char *name, char *buf, size_t buf_size)
{
	uint32_t i;
	uint64_t host_hwcap;

	if (!ldcache_refresh())
		return -1;
	host_hwcap = (uint64_t)(unsigned long)__hwcap;

	for (i = 0; i < ldcache.nlibs; i++) {
		size_t ent_off = ldcache.table_off + (size_t)i * (ldcache.is_new ? 24 : 12);
		const unsigned char *ent = ldcache.map + ent_off;
		uint32_t flags = ldcache_u32(ent);
		uint32_t key_off = ldcache_u32(ent + 4);
		uint32_t val_off = ldcache_u32(ent + 8);
		uint64_t hwcap = ldcache.is_new ? ldcache_u64(ent + 16) : 0;
		const char *key, *val;
		size_t vlen;
		int fd;
		Ehdr eh;
		ssize_t rd;

		if ((flags & 0xffU) != 1U && (flags & 0xffU) != 3U)
			continue;
		if (LDCACHE_ARCH_FLAG >= 0 && (flags & 0xff00U) != (uint32_t)LDCACHE_ARCH_FLAG)
			continue;
		if (hwcap != 0) {
			if ((hwcap & (1ULL << 62)) || (hwcap & ~host_hwcap) != 0)
				continue;
		}
		key = ldcache_str(key_off);
		val = ldcache_str(val_off);
		if (!key || !val || strcmp(key, name) != 0)
			continue;
		vlen = strlen(val);
		if (vlen >= buf_size)
			continue;
		memcpy(buf, val, vlen + 1);
		fd = open(buf, O_RDONLY | O_CLOEXEC);
		if (fd < 0)
			continue;
		rd = read(fd, &eh, sizeof eh);
		if (rd != (ssize_t)sizeof eh
		    || lseek(fd, 0, SEEK_SET) < 0
		    || memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0
		    || eh.e_ident[EI_CLASS] != LDCACHE_ELF_CLASS
		    || eh.e_ident[EI_DATA] != (__BYTE_ORDER == __LITTLE_ENDIAN ? ELFDATA2LSB : ELFDATA2MSB)
		    || (eh.e_type != ET_DYN && eh.e_type != ET_EXEC)
#ifdef LDCACHE_ELF_MACHINE
		    || eh.e_machine != LDCACHE_ELF_MACHINE
#endif
		    ) {
			close(fd);
			continue;
		}
		return fd;
	}
	return -1;
}

static int audit_tier_path_open(struct dso *needed_by, Lmid_t nsid,
	const char *name, unsigned int ser_flag, const char *search_path,
	char *buf, size_t buf_sz)
{
	if (nauditors > 0 && nsid < DL_NS_MAX && !__pthread_self()->audit_depth) {
		char aud_buf[PATH_MAX];
		unsigned sec = libc.secure ? LA_SER_SECURE : 0;
		const char *cand = audit_objsearch(needed_by, name, ser_flag | sec, aud_buf, sizeof aud_buf);
		if (!cand) return -1;
		if (strchr(cand, '/')) {
			int fd = open(cand, O_RDONLY|O_CLOEXEC);
			if (fd >= 0) {
				size_t len = strlen(cand);
				if (len >= buf_sz) {
					close(fd);
					return -1;
				}
				memcpy(buf, cand, len + 1);
			}
			return fd;
		}
		return path_open(cand, search_path, buf, buf_sz);
	}
	return path_open(name, search_path, buf, buf_sz);
}

static int audit_tier_cache_open(struct dso *needed_by, Lmid_t nsid,
	const char *name, char *buf, size_t buf_sz)
{
	if (nauditors > 0 && nsid < DL_NS_MAX && !__pthread_self()->audit_depth) {
		char aud_buf[PATH_MAX];
		unsigned sec = libc.secure ? LA_SER_SECURE : 0;
		const char *cand = audit_objsearch(needed_by, name, LA_SER_CONFIG | sec, aud_buf, sizeof aud_buf);
		if (!cand) return -1;
		if (strchr(cand, '/')) {
			int fd = open(cand, O_RDONLY|O_CLOEXEC);
			if (fd >= 0) {
				size_t len = strlen(cand);
				if (len >= buf_sz) {
					close(fd);
					return -1;
				}
				memcpy(buf, cand, len + 1);
			}
			return fd;
		}
		return cache_open(cand, buf, buf_sz);
	}
	return cache_open(name, buf, buf_sz);
}

static int ldso_referenced;

static void attach_ldso_to_base_ns(void)
{
	struct dso_ns *ns = &dso_ns[LM_ID_BASE];
	if (!ldso.prev && ns->tail) {
		ns->tail->next = &ldso;
		ldso.prev = ns->tail;
		ns->tail = &ldso;
		audit_objopen_dso(&ldso);
	}
}

static struct dso *find_loaded_named_dso(struct dso_ns *ns, Lmid_t nsid, const char *name)
{
	for (struct dso *p = (nsid == 0 && ns->head) ? ns->head->next : ns->head; p; p = p->next) {
		if (!p->unloading && ((p->shortname && !strcmp(p->shortname, name))
		    || (p->soname && !strcmp(p->soname, name)))) {
			return p;
		}
	}
	return 0;
}

static int search_explicit_rpath(struct dso *needed_by, Lmid_t nsid, const char *name,
	char *buf, size_t buf_size, int match_runpath)
{
	int fd = -1;
	if (!needed_by) return -1;
	if (!match_runpath) {
		if (needed_by->has_runpath) return -1;
		for (struct dso *p = needed_by; fd == -1 && p; p = p->needed_by) {
			if (p->has_runpath) continue;
			if (fixup_rpath(p, buf, buf_size) < 0)
				return -2; /* Inhibit further search. */
			if (p->rpath) {
				if (ld_debug_mask & D_LIBS)
					ld_dbg(D_LIBS, "find library=%s; searching rpath=%s (from %s)", name, p->rpath, p->name);
				fd = audit_tier_path_open(needed_by, nsid, name, LA_SER_RUNPATH, p->rpath, buf, buf_size);
			}
		}
		return fd;
	}
	if (!needed_by->has_runpath) return -1;
	if (fixup_rpath(needed_by, buf, buf_size) < 0)
		return -2; /* Inhibit further search. */
	if (needed_by->rpath) {
		if (ld_debug_mask & D_LIBS)
			ld_dbg(D_LIBS, "find library=%s; searching runpath=%s (from %s)", name, needed_by->rpath, needed_by->name);
		fd = audit_tier_path_open(needed_by, nsid, name, LA_SER_RUNPATH, needed_by->rpath, buf, buf_size);
	}
	return fd;
}

static struct dso *load_library(const char *name, struct dso *needed_by, Lmid_t nsid)
{
	struct dso_ns *ns = &dso_ns[nsid];
	char buf[PATH_MAX];
	const char *pathname;
	unsigned char *map;
	struct dso *p, temp_dso = {0};
	int fd = -1;
	struct stat st;
	size_t alloc_size;
	int n_th = 0;
	int is_self = 0;

	if (!*name) {
		errno = EINVAL;
		return 0;
	}

	/* Catch and block attempts to reload the implementation itself, unless
	 * a dependent explicitly bundles an unversioned non-libc core library
	 * (such as libdl.so or libpthread.so) via its RPATH/RUNPATH. */
	int self_id = match_self_lib(name);
	if (self_id >= 0) {
		size_t nlen = strlen(name);
		if (self_id >= 1 && self_id < 10 && !strchr(name, '/')
		    && nlen > 3 && !strcmp(name + nlen - 3, ".so")) {
			p = find_loaded_named_dso(ns, nsid, name);
			if (p) return p;
			if (!noload && needed_by && nlen <= NAME_MAX) {
				int rfd = search_explicit_rpath(needed_by, nsid, name, buf, sizeof buf,
					needed_by->has_runpath);
				if (rfd >= 0) {
					unsigned char magic[SELFMAG];
					if (pread(rfd, magic, sizeof magic, 0) == sizeof magic
					    && !memcmp(magic, ELFMAG, SELFMAG)
					    && fstat(rfd, &st) == 0
					    && !(ldso.ino && st.st_dev == ldso.dev && st.st_ino == ldso.ino)) {
						fd = rfd;
						pathname = buf;
						if (ld_debug_mask & D_LIBS)
							ld_dbg(D_LIBS, "found bundled core library=%s at %s", name, buf);
						goto have_fd;
					}
					close(rfd);
				}
			}
		}
		if (ldd_mode && self_id < 15) {
			/* Track which names have been resolved
			 * and only report each one once. */
			static unsigned char ldd_reported[16];
			if ((size_t)self_id < sizeof ldd_reported && !ldd_reported[self_id]) {
				ldd_reported[self_id] = 1;
				dprintf(1, "\t%s => %s (%p)\n",
					name, ldso.name,
					ldso.base);
			}
		}
		is_self = 1;
	}
	if (is_self) {
		if (nsid == 0 && !ldso.prev) {
			if (self_id == 0 || self_id >= 14)
				attach_ldso_to_base_ns();
			else
				ldso_referenced = 1;
		}
		return &ldso;
	}
	char orig_aud_buf[PATH_MAX];
	if (nauditors > 0 && nsid < DL_NS_MAX && !__pthread_self()->audit_depth) {
		unsigned sec = libc.secure ? LA_SER_SECURE : 0;
		const char *cand = audit_objsearch(needed_by, name, LA_SER_ORIG | sec,
			orig_aud_buf, sizeof orig_aud_buf);
		if (!cand) return 0;
		name = cand;
	}
	if (strchr(name, '/')) {
		pathname = name;
		fd = open(name, O_RDONLY|O_CLOEXEC);
	} else {
		/* Search for the name to see if it's already loaded */
		p = find_loaded_named_dso(ns, nsid, name);
		if (p) return p;
		if (strlen(name) > NAME_MAX) return 0;
		size_t nb_flags1 = needed_by ? needed_by->flags1 : 0;
		fd = search_explicit_rpath(needed_by, nsid, name, buf, sizeof buf, 0);
		if (fd == -1 && env_path) {
			if (ld_debug_mask & D_LIBS)
				ld_dbg(D_LIBS, "find library=%s; searching LD_LIBRARY_PATH=%s", name, env_path);
			fd = audit_tier_path_open(needed_by, nsid, name, LA_SER_LIBPATH, env_path, buf, sizeof buf);
		}
		if (fd == -1)
			fd = search_explicit_rpath(needed_by, nsid, name, buf, sizeof buf, 1);
		if (fd == -1 && !(nb_flags1 & DF_1_NODEFLIB)) {
			ensure_sys_path();
			if (sys_path_custom) {
				if (ld_debug_mask & D_LIBS)
					ld_dbg(D_LIBS, "find library=%s; searching sys_path=%s", name, sys_path);
				fd = audit_tier_path_open(needed_by, nsid, name, LA_SER_DEFAULT, sys_path, buf, sizeof buf);
			}
			if (fd == -1) {
				if (ld_debug_mask & D_LIBS)
					ld_dbg(D_LIBS, "find library=%s; trying cache=/etc/ld.so.cache", name);
				fd = audit_tier_cache_open(needed_by, nsid, name, buf, sizeof buf);
			}
			if (fd == -1) {
				const char *fallback_path = sys_path_custom ? default_sys_path : sys_path;
				if (ld_debug_mask & D_LIBS)
					ld_dbg(D_LIBS, "find library=%s; searching %s=%s", name,
						sys_path_custom ? "default_sys_path" : "sys_path",
						fallback_path);
				fd = audit_tier_path_open(needed_by, nsid, name, LA_SER_DEFAULT, fallback_path, buf, sizeof buf);
			}
		}
		if (ld_debug_mask & D_LIBS) {
			if (fd >= 0) ld_dbg(D_LIBS, "found library=%s at %s", name, buf);
			else ld_dbg(D_LIBS, "failed to find library=%s", name);
		}
		pathname = buf;
	}
	if (fd < 0) return 0;
	if (fstat(fd, &st) < 0) {
		close(fd);
		return 0;
	}
have_fd:
	for (p = (nsid == 0 && ns->head) ? ns->head->next : ns->head; p; p = p->next) {
		if (!p->unloading && p->dev == st.st_dev && p->ino == st.st_ino) {
			/* If this library was previously loaded with a
			 * pathname but a search found the same inode,
			 * setup its shortname so it can be found by name. */
			if (!p->shortname && pathname != name)
				p->shortname = strrchr(p->name, '/')+1;
			close(fd);
			return p;
		}
	}
	map = noload ? 0 : map_library(fd, &temp_dso);
	close(fd);
	if (!map) return 0;

	/* Avoid the danger of getting two versions of libc mapped into the
	 * same process when an absolute pathname was used. The symbols
	 * checked are chosen to catch both musl and glibc, and to avoid
	 * false positives from interposition-hack libraries. */
	decode_dyn(&temp_dso);
	if (find_sym(&temp_dso, "__libc_start_main", 1).sym &&
	    find_sym(&temp_dso, "stdin", 1).sym) {
		unmap_library(&temp_dso);
		return load_library("libc.so", needed_by, nsid);
	}
	if (runtime && (temp_dso.flags1 & DF_1_NOOPEN)) {
		unmap_library(&temp_dso);
		error("Cannot dynamically open shared library %s (DF_1_NOOPEN)", pathname);
		longjmp(*rtld_fail, 1);
	}
	if (runtime && (temp_dso.flags1 & DF_1_PIE)) {
		unmap_library(&temp_dso);
		error("Cannot dynamically load position-independent executable %s (DF_1_PIE)", pathname);
		longjmp(*rtld_fail, 1);
	}
	/* Past this point, if we haven't reached runtime yet, ldso has
	 * committed either to use the mapped library or to abort execution.
	 * Unmapping is not possible, so we can safely reclaim gaps. */
	if (!runtime && nsid < DL_NS_MAX) reclaim_gaps(&temp_dso);

	/* Allocate storage for the new DSO. When there is TLS, this
	 * storage must include a reservation for all pre-existing
	 * threads to obtain copies of both the new TLS, and an
	 * extended DTV capable of storing an additional slot for
	 * the newly-loaded DSO. */
	alloc_size = sizeof *p + strlen(pathname) + 1;
	p = calloc(1, alloc_size);
	if (!p) {
		unmap_library(&temp_dso);
		return 0;
	}
	memcpy(p, &temp_dso, sizeof temp_dso);
	p->dev = st.st_dev;
	p->ino = st.st_ino;
	p->needed_by = needed_by;
	p->name = p->buf;
	p->runtime_loaded = runtime;
	strcpy(p->name, pathname);
	/* Add a shortname only if name arg was not an explicit pathname. */
	if (pathname != name) p->shortname = strrchr(p->name, '/')+1;
	if (p->tls.image) {
		size_t flags = 0;
		struct tls_slot *ts = 0;
		if (!runtime) {
			p->static_tls = 1;
		} else {
			search_vec(p->dynv, &flags, DT_FLAGS);
			if ((flags & DF_STATIC_TLS) && p->tls.align <= tls_align) {
				size_t rem = static_tls_limit - static_tls_offset;
#ifdef TLS_ABOVE_TP
				size_t adj = (p->tls.align - 1) &
					(-static_tls_offset + (uintptr_t)p->tls.image);
				if (p->tls.size <= rem && adj <= rem - p->tls.size) {
					p->tls.offset = static_tls_offset + adj;
					static_tls_offset = p->tls.offset + p->tls.size;
					p->static_tls = 1;
				}
#else
				if (p->tls.size <= rem
				    && p->tls.align - 1 <= SIZE_MAX - (static_tls_offset + p->tls.size)) {
					size_t end = static_tls_offset + p->tls.size + p->tls.align - 1;
					end -= (end + (uintptr_t)p->tls.image) & (p->tls.align - 1);
					if (end <= static_tls_limit) {
						p->tls.offset = end;
						static_tls_offset = end;
						p->static_tls = 1;
					}
				}
#endif
			}
		}
		if (runtime && !p->static_tls) {
			n_th = libc.threads_minus_1 + 1;
			size_t per_th = p->tls.size + p->tls.align;
			if (per_th && (size_t)n_th > SIZE_MAX / per_th) {
				unmap_library(p);
				free(p);
				return 0;
			}
			if (per_th) {
				p->tls_runtime_buf = calloc((size_t)n_th, per_th);
				if (!p->tls_runtime_buf) {
					unmap_library(p);
					free(p);
					return 0;
				}
			}
			for (struct tls_slot *s = tls_slots_head; s; s = s->next) {
				if (!s->in_use && s != &app_tls_slot) {
					ts = s;
					break;
				}
			}
		}
		if (ts) {
			p->tls_id = ts->id;
			ts->in_use = 1;
			ts->owner = p;
			ts->mod.image = p->tls.image;
			ts->mod.len = p->tls.len;
			ts->mod.size = p->tls.size;
			ts->mod.align = p->tls.align;
			if (p->tls.size <= ts->alloc_size && p->tls.align <= ts->alloc_align) {
				p->tls.offset = ts->mod.offset;
			} else {
				tls_align = MAXP2(tls_align, p->tls.align);
				if (tls_offset < static_tls_limit)
					tls_offset = static_tls_limit;
#ifdef TLS_ABOVE_TP
				p->tls.offset = tls_offset + ((p->tls.align-1) &
					(-tls_offset + (uintptr_t)p->tls.image));
				tls_offset = p->tls.offset + p->tls.size;
#else
				tls_offset += p->tls.size + p->tls.align - 1;
				tls_offset -= (tls_offset + (uintptr_t)p->tls.image)
					& (p->tls.align-1);
				p->tls.offset = tls_offset;
#endif
				ts->mod.offset = p->tls.offset;
				ts->alloc_size = p->tls.size;
				ts->alloc_align = p->tls.align;
			}
		} else {
			ts = calloc(1, sizeof *ts);
			if (!ts) {
				free(p->tls_runtime_buf);
				unmap_library(p);
				free(p);
				return 0;
			}
			p->tls_id = ++tls_cnt;
			if (!p->static_tls || !runtime) {
				tls_align = MAXP2(tls_align, p->tls.align);
				if (runtime && tls_offset < static_tls_limit)
					tls_offset = static_tls_limit;
#ifdef TLS_ABOVE_TP
				p->tls.offset = tls_offset + ((p->tls.align-1) &
					(-tls_offset + (uintptr_t)p->tls.image));
				tls_offset = p->tls.offset + p->tls.size;
#else
				tls_offset += p->tls.size + p->tls.align - 1;
				tls_offset -= (tls_offset + (uintptr_t)p->tls.image)
					& (p->tls.align-1);
				p->tls.offset = tls_offset;
#endif
			}
			ts->mod = p->tls;
			ts->mod.next = 0;
			ts->id = p->tls_id;
			ts->alloc_size = p->tls.size;
			ts->alloc_align = p->tls.align;
			ts->in_use = 1;
			ts->owner = p;
			if (tls_slots_tail) tls_slots_tail->next = ts;
			else tls_slots_head = ts;
			tls_slots_tail = ts;
			if (tls_tail) tls_tail->next = &ts->mod;
			else libc.tls_head = &ts->mod;
			tls_tail = &ts->mod;
		}
		if (ld_debug_mask & D_TLS)
			ld_dbg(D_TLS, "TLS module %s: modid=%zu static=%d size=%zu align=%zu offset=%zu static_used=%zu/%zu",
				p->name, p->tls_id, (int)p->static_tls, p->tls.size,
				p->tls.align, p->tls.offset, static_tls_offset, static_tls_limit);
	}

	p->nsid = nsid;
	if (!ns->tail) {
		ns->head = ns->tail = p;
	} else {
		ns->tail->next = p;
		p->prev = ns->tail;
		ns->tail = p;
	}

	parse_versions(p);

	if (DL_FDPIC) makefuncdescs(p);
	if (ld_debug_mask & D_FILES) {
		ld_dbg(D_FILES, "file=%s; generated link map base=%p nsid=%ld",
			p->name, p->base, (long)p->nsid);
		if (p->flags1 & ~KNOWN_DF1_MASK)
			ld_dbg(D_FILES, "file=%s; unhandled DT_FLAGS_1=0x%zx",
				p->name, p->flags1 & ~KNOWN_DF1_MASK);
	}

	if (ldd_mode) {
		if (pathname == name)
			dprintf(1, "\t%s (%p)\n", name, p->base);
		else
			dprintf(1, "\t%s => %s (%p)\n", name, pathname, p->base);
	} else if (nsid < DL_NS_MAX && !ns->reserved) {
		audit_load_dso_auditors(p);
		audit_objopen_dso(p);
	}

	return p;
}

struct missing_dep {
	struct missing_dep *next;
	char name[];
};
static struct missing_dep *missing_deps;

static int missing_seen(const char *name)
{
	for (struct missing_dep *m = missing_deps; m; m = m->next)
		if (!strcmp(m->name, name))
			return 1;
	size_t len = strlen(name) + 1;
	struct missing_dep *n = malloc(sizeof *n + len);
	if (n) {
		memcpy(n->name, name, len);
		n->next = missing_deps;
		missing_deps = n;
	}
	return 0;
}

static void load_direct_deps(struct dso *p)
{
	size_t i, cnt=0;

	if (p->deps) return;
	/* For head, all preloads are direct pseudo-dependencies.
	 * Count and include them now to avoid realloc later. */
	if (p == app_dso) for (struct dso *q=p->next; q; q=q->next)
		cnt++;
	for (i=0; p->dynv[i]; i+=2)
		if (p->dynv[i] == DT_NEEDED) cnt++;
	/* Use builtin buffer for apps with no external deps, to
	 * preserve property of no runtime failure paths. */
	p->deps = (p == app_dso && cnt<2) ? builtin_deps :
		calloc(cnt+1, sizeof *p->deps);
	if (!p->deps) {
		error("Error loading dependencies for %s", p->name);
		if (runtime) longjmp(*rtld_fail, 1);
	}
	cnt=0;
	if (p == app_dso) for (struct dso *q=p->next; q; q=q->next)
		p->deps[cnt++] = q;
	for (i=0; p->dynv[i]; i+=2) {
		if (p->dynv[i] != DT_NEEDED) continue;
		const char *depname = p->strings + p->dynv[i+1];
		char dep_exp[PATH_MAX], orig_tmp[PATH_MAX];
		if (strchr(depname, '$')
		    && expand_origin_str(p, depname, 0, dep_exp, sizeof dep_exp, orig_tmp, sizeof orig_tmp) > 0)
			depname = dep_exp;
		struct dso *dep = load_library(depname, p, p->nsid);
		if (!dep) {
			if (ldd_mode) {
				if (!missing_seen(depname))
					dprintf(1, "\t%s => not found\n", depname);
				continue;
			}
			error("Error loading shared library %s: %m (needed by %s)",
				depname, p->name);
			if (runtime) longjmp(*rtld_fail, 1);
			continue;
		}
		p->deps[cnt++] = dep;
	}
	p->deps[cnt] = 0;
	p->ndeps_direct = cnt;
}

static void load_deps(struct dso *p)
{
	if (p->deps) return;
	for (; p; p=p->next)
		load_direct_deps(p);
}

static void extend_bfs_deps(struct dso *p)
{
	size_t i, j, cnt, ndeps_all;
	struct dso **tmp;

	/* Can't use realloc if the original p->deps was allocated at
	 * program entry and malloc has been replaced, or if it's
	 * the builtin non-allocated trivial main program deps array. */
	int no_realloc = (__malloc_replaced && !p->runtime_loaded)
		|| p->deps == builtin_deps || p->deps == no_deps;

	if (p->bfs_built) return;
	ndeps_all = p->ndeps_direct;

	/* Mark existing (direct) deps so they won't be duplicated. */
	for (i=0; p->deps[i]; i++)
		p->deps[i]->mark = 1;

	/* For each dependency already in the list, copy its list of direct
	 * dependencies to the list, excluding any items already in the
	 * list. Note that the list this loop iterates over will grow during
	 * the loop, but since duplicates are excluded, growth is bounded. */
	for (i=0; p->deps[i]; i++) {
		struct dso *dep = p->deps[i];
		for (j=cnt=0; j<dep->ndeps_direct; j++)
			if (!dep->deps[j]->mark) cnt++;
		tmp = no_realloc ? 
			malloc(sizeof(*tmp) * (ndeps_all+cnt+1)) :
			realloc(p->deps, sizeof(*tmp) * (ndeps_all+cnt+1));
		if (!tmp) {
			error("Error recording dependencies for %s", p->name);
			if (runtime) longjmp(*rtld_fail, 1);
			continue;
		}
		if (no_realloc) {
			memcpy(tmp, p->deps, sizeof(*tmp) * (ndeps_all+1));
			no_realloc = 0;
		}
		p->deps = tmp;
		for (j=0; j<dep->ndeps_direct; j++) {
			if (dep->deps[j]->mark) continue;
			dep->deps[j]->mark = 1;
			p->deps[ndeps_all++] = dep->deps[j];
		}
		p->deps[ndeps_all] = 0;
	}
	p->bfs_built = 1;
	for (struct dso *q = dso_ns[p->nsid].head; q; q = q->next)
		q->mark = 0;
	ldso.mark = 0;
}

static void load_preload(char *s)
{
	int tmp;
	char *z;
	for (z=s; *z; s=z) {
		for (   ; *s && (isspace(*s) || *s==':'); s++);
		for (z=s; *z && !isspace(*z) && *z!=':'; z++);
		tmp = *z;
		*z = 0;
		struct dso *p = load_library(s, 0, LM_ID_BASE);
		if (p && p != &ldso)
			p->is_interpose = 1;
		*z = tmp;
	}
}

static void rebuild_syms(struct dso_ns *ns)
{
	struct dso *p;
	ns->syms_head = ns->syms_tail = 0;
	for (p = ns->head; p; p = p->next)
		p->syms_next = 0;
	for (int pass = 0; pass < 2; pass++) {
		int want_interpose = (pass == 0);
		for (p = ns->head; p; p = p->next) {
			if (!p->in_syms || !!p->is_interpose != want_interpose)
				continue;
			if (!ns->syms_head) ns->syms_head = ns->syms_tail = p;
			else {
				ns->syms_tail->syms_next = p;
				ns->syms_tail = p;
			}
		}
	}
	if (ld_debug_mask & D_SCOPES)
		ld_dbg(D_SCOPES, "scope update: head=%s tail=%s",
			ns->syms_head ? ns->syms_head->name : "(null)",
			ns->syms_tail ? ns->syms_tail->name : "(null)");
}

static void do_mips_relocs(struct dso *p, size_t *got, int pass, int *has_ifunc)
{
	size_t i, j, rel[2];
	unsigned char *base = p->base;
	i=0; search_vec(p->dynv, &i, DT_MIPS_LOCAL_GOTNO);
	if (p==&ldso) {
		got += i;
	} else if (pass == 1) {
		while (i--) *got++ += (size_t)base;
	} else {
		got += i;
	}
	j=0; search_vec(p->dynv, &j, DT_MIPS_GOTSYM);
	i=0; search_vec(p->dynv, &i, DT_MIPS_SYMTABNO);
	Sym *sym = p->syms + j;
	rel[0] = (unsigned char *)got - base;
	for (i-=j; i; i--, sym++, rel[0]+=sizeof(size_t)) {
		rel[1] = R_INFO(sym-p->syms, R_MIPS_JUMP_SLOT);
		do_relocs(p, rel, sizeof rel, 2, pass, has_ifunc);
	}
}

static unsigned char *static_tls_slot(pthread_t td, const struct dso *p)
{
#ifdef TLS_ABOVE_TP
	return (unsigned char *)td + sizeof(struct pthread) + p->tls.offset;
#else
	return (unsigned char *)td - p->tls.offset;
#endif
}

static void init_tls_slot(unsigned char *dst, const struct tls_module *tls)
{
	if (tls->len) memcpy(dst, tls->image, tls->len);
	if (tls->size > tls->len)
		memset(dst + tls->len, 0, tls->size - tls->len);
}

static void refresh_static_tls(struct dso *p)
{
	if (!initial_tls_ready) return;
	if ((!runtime || p->static_tls) && p->tls.size)
		init_tls_slot(static_tls_slot(__pthread_self(), p), &p->tls);
}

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

static void reloc_one(struct dso *p)
{
	size_t dyn[DYN_CNT];
	int has_ifunc = 0;

	if (p->relocated || p->mark) return;
	p->mark = 1;
	if (ld_debug_mask & D_RELOC)
		ld_dbg(D_RELOC, "relocation processing: %s", p->name);

	if (dso_ns[0].head != &ldso && p->deps) {
		for (size_t i = 0; p->deps[i]; i++) {
			if (p->deps[i] == &ldso) continue;
			reloc_one(p->deps[i]);
		}
	}

	decode_vec(p->dynv, dyn, DYN_CNT);
	if (NEED_MIPS_GOT_RELOCS)
		do_mips_relocs(p, laddr(p, dyn[DT_PLTGOT]), 1, &has_ifunc);
	do_relocs(p, laddr(p, dyn[DT_JMPREL]), dyn[DT_PLTRELSZ],
		2+(dyn[DT_PLTREL]==DT_RELA), 1, &has_ifunc);
	do_relocs(p, laddr(p, dyn[DT_REL]), dyn[DT_RELSZ], 2, 1, &has_ifunc);
	do_relocs(p, laddr(p, dyn[DT_RELA]), dyn[DT_RELASZ], 3, 1, &has_ifunc);
	if (!DL_FDPIC)
		do_relr_relocs(p, laddr(p, dyn[DT_RELR]), dyn[DT_RELRSZ]);

	if (dso_ns[0].head != &ldso) {
		if (!runtime || has_ifunc)
			refresh_static_tls(p);
		if (has_ifunc) {
			if (NEED_MIPS_GOT_RELOCS)
				do_mips_relocs(p, laddr(p, dyn[DT_PLTGOT]), 2, 0);
			do_relocs(p, laddr(p, dyn[DT_JMPREL]), dyn[DT_PLTRELSZ],
				2+(dyn[DT_PLTREL]==DT_RELA), 2, 0);
			do_relocs(p, laddr(p, dyn[DT_REL]), dyn[DT_RELSZ], 2, 2, 0);
			do_relocs(p, laddr(p, dyn[DT_RELA]), dyn[DT_RELASZ], 3, 2, 0);
			refresh_static_tls(p);
		}
		adjust_dyn_ptrs(p);
		if (p->relro_start != p->relro_end) {
			long ret = __syscall(SYS_mprotect, laddr(p, p->relro_start),
				p->relro_end-p->relro_start, PROT_READ);
			if (ret != 0 && ret != -ENOSYS) {
				set_errno(-ret);
				error("Error relocating %s: RELRO protection failed: %m",
					p->name);
				if (runtime) longjmp(*rtld_fail, 1);
			}
		}
	}

	p->mark = 0;
	p->relocated = 1;
}

static void reloc_all(struct dso *p)
{
	for (; p; p=p->next) {
		if (p == &ldso && dso_ns[0].head != &ldso) continue;
		reloc_one(p);
	}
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
			if (!runtime && ph->p_memsz > __default_stacksize) {
				__default_stacksize =
					ph->p_memsz < DEFAULT_STACK_MAX ?
					ph->p_memsz : DEFAULT_STACK_MAX;
			}
		}
		if (ph->p_type != PT_LOAD) continue;
		if (ph->p_vaddr < min_addr)
			min_addr = ph->p_vaddr;
		if (ph->p_vaddr+ph->p_memsz > max_addr)
			max_addr = ph->p_vaddr+ph->p_memsz;
	}
	min_addr &= -PAGE_SIZE;
	max_addr = (max_addr + PAGE_SIZE-1) & -PAGE_SIZE;
	p->map = p->base + min_addr;
	p->map_len = max_addr - min_addr;
	p->kernel_mapped = 1;
}

void __libc_exit_fini()
{
	struct dso *p;
	size_t dyn[DYN_CNT];
	pthread_t self = __pthread_self();

	/* Take both locks before setting shutting_down, so that
	 * either lock is sufficient to read its value. The lock
	 * order matches that in dlopen to avoid deadlock. */
	pthread_rwlock_wrlock(&lock);
	pthread_mutex_lock(&init_fini_lock);
	shutting_down = 1;
	pthread_rwlock_unlock(&lock);
	while ((p = fini_head)) {
		fini_head = p->fini_next;
		p->fini_next = 0;
		while (p->ctor_visitor && p->ctor_visitor!=self)
			pthread_cond_wait(&ctor_cond, &init_fini_lock);
		if (!p->constructed) continue;
		p->constructed = 0;
		p->ctor_visitor = self;
		decode_vec(p->dynv, dyn, DYN_CNT);
		if (ld_debug_mask & D_FILES)
			ld_dbg(D_FILES, "calling fini: %s", p->name);
		pthread_mutex_unlock(&init_fini_lock);
		if (dyn[0] & (1<<DT_FINI_ARRAY)) {
			size_t n = dyn[DT_FINI_ARRAYSZ]/sizeof(size_t);
			size_t *fn = (size_t *)laddr(p, dyn[DT_FINI_ARRAY])+n;
			while (n--) ((void (*)(void))*--fn)();
		}
#ifndef NO_LEGACY_INITFINI
		if ((dyn[0] & (1<<DT_FINI)) && dyn[DT_FINI])
			fpaddr(p, dyn[DT_FINI])();
#endif
		pthread_mutex_lock(&init_fini_lock);
		p->ctor_visitor = 0;
		pthread_cond_broadcast(&ctor_cond);
	}
	pthread_mutex_unlock(&init_fini_lock);
	if (nauditors > 0) {
		for (int ns = 0; ns < DL_NS_MAX; ns++) {
			if (!dso_ns[ns].active || dso_ns[ns].reserved || !dso_ns[ns].head)
				continue;
			audit_activity(ns, LA_ACT_DELETE);
			for (struct dso *q = dso_ns[ns].head; q; q = q->next)
				audit_objclose_dso(q);
			audit_activity(ns, LA_ACT_CONSISTENT);
		}
	}
}

void __ldso_atfork(int who)
{
	if (who<0) {
		pthread_rwlock_wrlock(&lock);
		pthread_mutex_lock(&init_fini_lock);
	} else {
		pthread_mutex_unlock(&init_fini_lock);
		pthread_rwlock_unlock(&lock);
	}
}

static struct dso **queue_ctors(struct dso *dso)
{
	size_t cnt, qpos, spos, i;
	struct dso *p, **queue, **stack;

	if (ldd_mode) return 0;

	/* Bound on queue size is the total number of indirect deps.
	 * If a bfs deps list was built, we can use it. Otherwise,
	 * bound by the total number of DSOs, which is always safe and
	 * is reasonable we use it (for main app at startup). */
	if (dso->bfs_built) {
		for (cnt=0; dso->deps[cnt]; cnt++)
			dso->deps[cnt]->mark = 0;
		cnt++; /* self, not included in deps */
	} else {
		for (cnt=0, p=dso_ns[dso->nsid].head; p; cnt++, p=p->next)
			p->mark = 0;
		ldso.mark = 0;
	}
	cnt++; /* termination slot */
	if (dso == app_dso && cnt <= countof(builtin_ctor_queue))
		queue = builtin_ctor_queue;
	else
		queue = calloc(cnt, sizeof *queue);

	if (!queue) {
		error("Error allocating constructor queue: %m\n");
		if (runtime) longjmp(*rtld_fail, 1);
		return 0;
	}

	/* Opposite ends of the allocated buffer serve as an output queue
	 * and a working stack. Setup initial stack with just the argument
	 * dso and initial queue empty... */
	stack = queue;
	qpos = 0;
	spos = cnt;
	stack[--spos] = dso;
	dso->next_dep = 0;
	dso->mark = 1;

	/* Then perform pseudo-DFS sort, but ignoring circular deps. */
	while (spos<cnt) {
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
	for (i=0; i<qpos; i++) queue[i]->mark = 0;
	size_t ins = 0;
	for (i=0; i<qpos; i++) {
		if (queue[i]->flags1 & DF_1_INITFIRST) {
			if (i != ins) {
				struct dso *tmp = queue[i];
				memmove(queue + ins + 1, queue + ins, (i - ins) * sizeof *queue);
				queue[ins] = tmp;
			}
			ins++;
		}
	}
	for (i=0; i<qpos; i++)
		if (queue[i]->ctor_visitor && queue[i]->ctor_visitor->tid < 0) {
			error("State of %s is inconsistent due to multithreaded fork\n",
				queue[i]->name);
			free(queue);
			if (runtime) longjmp(*rtld_fail, 1);
		}

	return queue;
}

static int dls_argc;
static char **dls_argv;

static void do_init_fini(struct dso **queue)
{
	struct dso *p;
	size_t dyn[DYN_CNT], i;
	pthread_t self = __pthread_self();

	if (!queue) return;

	pthread_mutex_lock(&init_fini_lock);
	for (i=0; (p=queue[i]); i++) {
		while ((p->ctor_visitor && p->ctor_visitor!=self) || shutting_down)
			pthread_cond_wait(&ctor_cond, &init_fini_lock);
		if (p->ctor_visitor || p->constructed)
			continue;
		p->ctor_visitor = self;
		
		decode_vec(p->dynv, dyn, DYN_CNT);
		if (ld_debug_mask & D_FILES)
			ld_dbg(D_FILES, "calling fini: %s", p->name);
		if (dyn[0] & ((1<<DT_FINI) | (1<<DT_FINI_ARRAY))) {
			p->fini_next = fini_head;
			fini_head = p;
		}

		pthread_mutex_unlock(&init_fini_lock);

		if (!(p == app_dso && libc.app_has_init)) {
#ifndef NO_LEGACY_INITFINI
			if ((dyn[0] & (1<<DT_INIT)) && dyn[DT_INIT]) {
				if (ld_debug_mask & D_FILES)
					ld_dbg(D_FILES, "calling init: %s", p->name);
				((void (*)(int, char **, char **))fpaddr(p, dyn[DT_INIT]))(dls_argc, dls_argv, __environ);
			}
#endif
			if (dyn[0] & (1<<DT_INIT_ARRAY)) {
				size_t n = dyn[DT_INIT_ARRAYSZ]/sizeof(size_t);
				if (n && (ld_debug_mask & D_FILES))
					ld_dbg(D_FILES, "calling init_array (%zu): %s", n, p->name);
				size_t *fn = laddr(p, dyn[DT_INIT_ARRAY]);
				while (n--) ((void (*)(int, char **, char **))*fn++)(dls_argc, dls_argv, __environ);
			}
		}

		pthread_mutex_lock(&init_fini_lock);
		p->ctor_visitor = 0;
		p->constructed = 1;
		pthread_cond_broadcast(&ctor_cond);
	}
	pthread_mutex_unlock(&init_fini_lock);
}

static int dls_preinit_done;

void __libc_start_init(void)
{
	if (!dls_preinit_done && app_dso) {
		dls_preinit_done = 1;
		size_t pre_v = 0, pre_sz = 0;
		if (search_vec(app_dso->dynv, &pre_v, DT_PREINIT_ARRAY)
		    && search_vec(app_dso->dynv, &pre_sz, DT_PREINIT_ARRAYSZ) && pre_sz) {
			size_t n = pre_sz / sizeof(size_t);
			size_t *fn = laddr(app_dso, pre_v);
			while (n--)
				((void (*)(int, char **, char **))*fn++)(dls_argc, dls_argv, __environ);
		}
	}
	if (main_ctor_queue) {
		do_init_fini(main_ctor_queue);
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
}

void __init_iplt(size_t *auxv)
{
}

static void update_tls_size()
{
	size_t total_tls = tls_offset > static_tls_limit ? tls_offset : static_tls_limit;
	libc.tls_cnt = tls_cnt;
	libc.tls_align = tls_align;
	libc.tls_size = ALIGN(
		(1+tls_cnt) * sizeof(void *) +
		total_tls +
		sizeof(struct pthread) +
		__rseq_tail +
		tls_align * 2,
	tls_align);
}

static void install_new_tls(uintptr_t *newdtv_slab)
{
	sigset_t set;
	pthread_t self = __pthread_self(), td;
	size_t i, old_cnt = dtv_installed_cnt;

	__block_app_sigs(&set);
	__tl_lock();
	for (i = 0, td = self; !i || td != self; i++, td = td->next) {
		size_t cur_cnt = td->dtv ? (size_t)td->dtv[0] : 0;
		uintptr_t *dtv = td->dtv;
		if (newdtv_slab && cur_cnt < tls_cnt) {
			dtv = newdtv_slab + i * (tls_cnt + 1);
			if (td->dtv)
				memcpy(dtv, td->dtv, (cur_cnt + 1) * sizeof(uintptr_t));
			dtv[0] = tls_cnt;
		}
		for (struct tls_slot *s = tls_slots_head; s; s = s->next) {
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

	/* Broadcast barrier to ensure initialized TLS contents and DTV slots
	 * are visible before publishing enlarged DTV pointers. */
	__membarrier_signal_locked();

	if (newdtv_slab) {
		for (i = 0, td = self; !i || td != self; i++, td = td->next) {
			if (!td->dtv || (size_t)td->dtv[0] < tls_cnt)
				td->dtv = newdtv_slab + i * (tls_cnt + 1);
		}
		dtv_installed_cnt = tls_cnt;
	}

	__tl_unlock();
	__restore_sigs(&set);
	if (ld_debug_mask & D_TLS)
		ld_dbg(D_TLS, "installed DTV update: old_cnt=%zu new_cnt=%zu", old_cnt, tls_cnt);
}

static uintptr_t *audit_ns_cookie(size_t aud_idx, Lmid_t nsid)
{
	if (nsid >= 0 && nsid < DL_NS_MAX && dso_ns[nsid].head)
		return &dso_ns[nsid].head->audit_cookie[aud_idx];
	if (nsid == LM_ID_BASE && app_dso)
		return &app_dso->audit_cookie[aud_idx];
	return &auditors[aud_idx].ns_cookie[nsid];
}

static void audit_activity_one(size_t i, Lmid_t nsid, unsigned int flag)
{
	if (!auditors[i].active || !auditors[i].la_activity) return;
	if (nsid < 0 || nsid >= DL_NS_MAX || dso_ns[nsid].reserved) return;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return;
	uintptr_t *cookie = audit_ns_cookie(i, nsid);
	if (!*cookie && dso_ns[nsid].head)
		*cookie = (uintptr_t)dso_ns[nsid].head;
	self->audit_depth++;
	auditors[i].la_activity(cookie, flag);
	self->audit_depth--;
}

static void audit_activity(Lmid_t nsid, unsigned int flag)
{
	if (!nauditors || nsid < 0 || nsid >= DL_NS_MAX || dso_ns[nsid].reserved)
		return;
	if (__pthread_self()->audit_depth) return;
	for (size_t i = 0; i < nauditors; i++)
		audit_activity_one(i, nsid, flag);
}

static const char *audit_objsearch(struct dso *needed_by, const char *name,
	unsigned int ser_flag, char *out_buf, size_t out_sz)
{
	if (!nauditors || !name || !out_buf || !out_sz) return name;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return name;

	const char *cur = name;
	for (size_t i = 0; i < nauditors; i++) {
		if (!auditors[i].active || !auditors[i].la_objsearch) continue;
		uintptr_t *cookie = needed_by ? &needed_by->audit_cookie[i]
			: audit_ns_cookie(i, LM_ID_BASE);
		self->audit_depth++;
		char *ret = auditors[i].la_objsearch(cur, cookie, ser_flag);
		self->audit_depth--;
		if (!ret) return 0;
		if (ret != cur) {
			size_t len = strnlen(ret, out_sz);
			if (len >= out_sz) return 0;
			memcpy(out_buf, ret, len + 1);
			cur = out_buf;
		}
	}
	return cur;
}

static void audit_objopen_one(size_t i, struct dso *p)
{
	if (!auditors[i].active) return;
	if (!p || p->nsid < 0 || p->nsid >= DL_NS_MAX || dso_ns[p->nsid].reserved)
		return;
	if (p->audit_opened_mask & (1U << i)) return;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return;

	p->audit_opened_mask |= (1U << i);
	if (!p->audit_cookie[i])
		p->audit_cookie[i] = (uintptr_t)p;
	if (auditors[i].la_objopen) {
		self->audit_depth++;
		unsigned int flg = auditors[i].la_objopen((struct link_map *)p, p->nsid, &p->audit_cookie[i]);
		self->audit_depth--;
		p->audit_flags[i] = flg & (LA_FLG_BINDTO | LA_FLG_BINDFROM);
	}
}

static void audit_objopen_dso(struct dso *p)
{
	if (!nauditors || !p || p->nsid < 0 || p->nsid >= DL_NS_MAX || dso_ns[p->nsid].reserved)
		return;
	if (__pthread_self()->audit_depth) return;
	for (size_t i = 0; i < nauditors; i++)
		audit_objopen_one(i, p);
}

static void audit_objclose_dso(struct dso *p)
{
	if (!nauditors || !p || p->nsid < 0 || p->nsid >= DL_NS_MAX || dso_ns[p->nsid].reserved)
		return;
	if (!p->audit_opened_mask) return;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return;
	for (size_t i = 0; i < nauditors; i++) {
		if (!auditors[i].active || !(p->audit_opened_mask & (1U << i)))
			continue;
		p->audit_opened_mask &= ~(1U << i);
		if (auditors[i].la_objclose) {
			self->audit_depth++;
			auditors[i].la_objclose(&p->audit_cookie[i]);
			self->audit_depth--;
		}
	}
}

static void audit_preinit(void)
{
	if (!nauditors || !app_dso) return;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return;
	for (size_t i = 0; i < nauditors; i++) {
		if (!auditors[i].active || !auditors[i].la_preinit) continue;
		self->audit_depth++;
		auditors[i].la_preinit(&app_dso->audit_cookie[i]);
		self->audit_depth--;
	}
}

static void *aud_sym_addr(struct dso *aud, const char *name)
{
	struct symdef def = find_sym_single(aud, name, 1, 0);
	if (!def.sym) return 0;
	if (DL_FDPIC && (def.sym->st_info & 0xf) == STT_FUNC)
		return aud->funcdescs + (def.sym - aud->syms);
	return laddr(aud, def.sym->st_value);
}

static void audit_cleanup_ns(Lmid_t aud_nsid, size_t orig_tls_cnt, size_t orig_tls_offset,
	struct tls_module *orig_tls_tail, size_t orig_tls_align,
	size_t orig_static_tls_offset, struct dso *orig_lazy_head)
{
	struct dso_ns *ans = &dso_ns[aud_nsid];
	struct dso *p, *next;

	for (struct dso **lp = &lazy_head; *lp;) {
		if ((*lp)->nsid == aud_nsid) *lp = (*lp)->lazy_next;
		else lp = &(*lp)->lazy_next;
	}
	for (p = ans->head; p; p = next) {
		next = p->next;
		if (p->tls_id > 0 && p->tls_id <= orig_tls_cnt)
			release_tls_slot(p->tls_id, orig_tls_offset);
		while (p->td_index) {
			void *tmp = p->td_index->next;
			free(p->td_index);
			p->td_index = tmp;
		}
		free(p->tls_runtime_buf);
		free(p->sym_deps);
		free(p->funcdescs);
		if (p->rpath != p->rpath_orig)
			free(p->rpath);
		free(p->origin);
		free(p->verinfo);
		free(p->deps);
		unmap_library(p);
		free(p);
	}
	if (!orig_tls_tail) {
		for (struct tls_slot *s = tls_slots_head, *sn; s; s = sn) {
			sn = s->next;
			if (s != &app_tls_slot) free(s);
		}
		tls_slots_head = tls_slots_tail = 0;
		libc.tls_head = tls_tail = 0;
	} else {
		struct tls_slot *last = container_of(orig_tls_tail, struct tls_slot, mod);
		for (struct tls_slot *s = last->next, *sn; s; s = sn) {
			sn = s->next;
			if (s != &app_tls_slot) free(s);
		}
		last->next = 0;
		tls_slots_tail = last;
		tls_tail = orig_tls_tail;
		tls_tail->next = 0;
	}
	tls_cnt = orig_tls_cnt;
	tls_offset = orig_tls_offset;
	tls_align = orig_tls_align;
	static_tls_offset = orig_static_tls_offset;
	if (!orig_lazy_head) lazy_head = 0;
	*ans = (struct dso_ns){0};
}

static void load_audit_module(const char *name, struct dso *req_by, int is_dt_audit)
{
	if (!name || !*name) return;
	if (libc.secure && is_dt_audit && strchr(name, '/')) {
		ld_dbg_warn("object '%s' rejected in DT_AUDIT/DT_DEPAUDIT under secure execution", name);
		return;
	}
	if (nauditors >= AUDIT_NS_MAX) {
		ld_dbg_warn("audit module limit exceeded; ignoring '%s'", name);
		return;
	}

	pthread_t self = __pthread_self();
	self->audit_depth++;

	int saved_ldso_fail = ldso_fail;
	jmp_buf *saved_rtld_fail = rtld_fail;
	jmp_buf aud_jb;
	ldso_fail = 0;

	Lmid_t aud_nsid = DL_NS_MAX + (Lmid_t)nauditors;
	struct dso_ns *volatile ans = &dso_ns[aud_nsid];
	struct tls_module *orig_tls_tail = tls_tail;
	size_t orig_tls_cnt = tls_cnt;
	size_t orig_tls_offset = tls_offset;
	size_t orig_tls_align = tls_align;
	size_t orig_static_tls_offset = static_tls_offset;
	struct dso *orig_lazy_head = lazy_head;
	*ans = (struct dso_ns){ .active = 1, .reserved = 1 };

	rtld_fail = &aud_jb;
	if (setjmp(aud_jb)) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		ld_dbg_warn("object '%s' cannot be loaded as audit interface; ignored", name);
		rtld_fail = saved_rtld_fail;
		ldso_fail = saved_ldso_fail;
		self->audit_depth--;
		return;
	}

	struct dso *nb = (!libc.secure && req_by) ? req_by : 0;
	struct dso *aud = load_library(name, nb, aud_nsid);
	if (!aud || aud == &ldso) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		ld_dbg_warn("object '%s' cannot be loaded as audit interface; ignored", name);
		rtld_fail = saved_rtld_fail;
		ldso_fail = saved_ldso_fail;
		self->audit_depth--;
		return;
	}

	for (size_t k = 0; k < nauditors; k++) {
		if (auditors[k].active && auditors[k].dso
		    && auditors[k].dso->dev == aud->dev && auditors[k].dso->ino == aud->ino) {
			audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
				orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
			rtld_fail = saved_rtld_fail;
			ldso_fail = saved_ldso_fail;
			self->audit_depth--;
			return;
		}
	}

	load_deps(aud);
	extend_bfs_deps(aud);
	for (struct dso *q = ans->head; q; q = q->next) {
		q->in_syms = 1;
		q->nodelete = 1;
		check_verneed(q);
	}
	rebuild_syms(ans);

	if (ldso_fail) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		ld_dbg_warn("object '%s' audit dependencies unresolved; ignored", name);
		rtld_fail = saved_rtld_fail;
		ldso_fail = saved_ldso_fail;
		self->audit_depth--;
		return;
	}

	unsigned int (*fn_ver)(unsigned int) =
		(unsigned int (*)(unsigned int))aud_sym_addr(aud, "la_version");
	if (!fn_ver) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		ld_dbg_warn("audit module '%s' does not define la_version; ignored", name);
		rtld_fail = saved_rtld_fail;
		ldso_fail = saved_ldso_fail;
		self->audit_depth--;
		return;
	}

	reloc_one(aud);
	if (ldso_fail) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		ld_dbg_warn("audit module '%s' relocation failed; ignored", name);
		rtld_fail = saved_rtld_fail;
		ldso_fail = saved_ldso_fail;
		self->audit_depth--;
		return;
	}

	if (initial_tls_ready) {
		int need_tls = 0;
		for (struct dso *q = ans->head; q; q = q->next) {
			if (q->tls_id > 0) {
				need_tls = 1;
				break;
			}
		}
		update_tls_size();
		if (need_tls) {
			uintptr_t *slab = 0;
			if (tls_cnt > dtv_installed_cnt) {
				size_t nth = (size_t)libc.threads_minus_1 + 1;
				slab = calloc(nth * (tls_cnt + 1), sizeof(uintptr_t));
				if (!slab) longjmp(aud_jb, 1);
			}
			install_new_tls(slab);
		}
	}

	struct dso **cq = queue_ctors(aud);
	if (cq) {
		do_init_fini(cq);
		free(cq);
	}

	unsigned int ver = fn_ver(LAV_CURRENT);
	if (ver == 0 || ver > LAV_CURRENT) {
		ld_dbg_warn("audit module '%s' returned unsupported version %u (LAV_CURRENT=%u); ignored",
			name, ver, (unsigned)LAV_CURRENT);
		ans->active = 0;
		ans->reserved = 0;
		rtld_fail = saved_rtld_fail;
		ldso_fail = saved_ldso_fail;
		self->audit_depth--;
		return;
	}

	size_t idx = nauditors++;
	struct audit_mod *m = &auditors[idx];
	memset(m, 0, sizeof *m);
	m->active = 1;
	m->nsid = aud_nsid;
	m->dso = aud;
	m->version = ver;
	m->la_version = fn_ver;
	m->la_activity = (void (*)(uintptr_t *, unsigned int))aud_sym_addr(aud, "la_activity");
	m->la_objsearch = (char *(*)(const char *, uintptr_t *, unsigned int))aud_sym_addr(aud, "la_objsearch");
	m->la_objopen = (unsigned int (*)(struct link_map *, Lmid_t, uintptr_t *))aud_sym_addr(aud, "la_objopen");
	m->la_preinit = (void (*)(uintptr_t *))aud_sym_addr(aud, "la_preinit");
	m->la_symbind32 = (uintptr_t (*)(Elf32_Sym *, unsigned int, uintptr_t *, uintptr_t *, unsigned int *, const char *))
		aud_sym_addr(aud, "la_symbind32");
	m->la_symbind64 = (uintptr_t (*)(Elf64_Sym *, unsigned int, uintptr_t *, uintptr_t *, unsigned int *, const char *))
		aud_sym_addr(aud, "la_symbind64");
	m->la_objclose = (unsigned int (*)(uintptr_t *))aud_sym_addr(aud, "la_objclose");

	rtld_fail = saved_rtld_fail;
	ldso_fail = saved_ldso_fail;
	self->audit_depth--;

	for (int ns = 0; ns < DL_NS_MAX; ns++) {
		if (!dso_ns[ns].active || dso_ns[ns].reserved || !dso_ns[ns].head)
			continue;
		int any_existing = 0;
		for (struct dso *q = dso_ns[ns].head; q; q = q->next) {
			if (q != req_by && !q->unloading) {
				any_existing = 1;
				break;
			}
		}
		int is_req_ns = (req_by && req_by->nsid == ns);
		if (!any_existing && !is_req_ns) continue;
		audit_activity_one(idx, ns, LA_ACT_ADD);
		for (struct dso *q = dso_ns[ns].head; q; q = q->next) {
			if (q != req_by && !q->unloading)
				audit_objopen_one(idx, q);
		}
		if (runtime && !is_req_ns)
			audit_activity_one(idx, ns, LA_ACT_CONSISTENT);
	}
}

static void load_audit_list(const char *list, struct dso *req_by, int is_dt_audit)
{
	if (!list || !*list) return;
	const char *seps = is_dt_audit ? ":" : ": \t\n";
	char tok[PATH_MAX];
	for (const char *p = list; *p;) {
		p += strspn(p, seps);
		size_t l = strcspn(p, seps);
		if (!l) break;
		if (l < sizeof tok) {
			memcpy(tok, p, l);
			tok[l] = 0;
			load_audit_module(tok, req_by, is_dt_audit);
		}
		p += l;
	}
}

static void audit_load_dso_auditors(struct dso *p)
{
	if (!p || ldd_mode) return;
	if (p->dt_audit) load_audit_list(p->dt_audit, p, 1);
	if (p->dt_depaudit) load_audit_list(p->dt_depaudit, p, 1);
}

/* Stage 1 of the dynamic linker is defined in dlstart.c. It calls the
 * following stage 2 and stage 3 functions via primitive symbolic lookup
 * since it does not have access to their addresses to begin with. */

/* Stage 2 of the dynamic linker is called after relative relocations 
 * have been processed. It can make function calls to static functions
 * and access string literals and static data, but cannot use extern
 * symbols. Its job is to perform symbolic relocations on the dynamic
 * linker itself, but some of the relocations performed may need to be
 * replaced later due to copy relocations in the main program. */

hidden void __dls2(unsigned char *base, size_t *sp)
{
	size_t *auxv;
	for (auxv=sp+1+*sp+1; *auxv; auxv++);
	auxv++;
	if (DL_FDPIC) {
		void *p1 = (void *)sp[-2];
		void *p2 = (void *)sp[-1];
		if (!p1) {
			size_t aux[AUX_CNT];
			decode_vec(auxv, aux, AUX_CNT);
			if (aux[AT_BASE]) ldso.base = (void *)aux[AT_BASE];
			else ldso.base = (void *)(aux[AT_PHDR] & -4096);
		}
		app_loadmap = p2 ? p1 : 0;
		ldso.loadmap = p2 ? p2 : p1;
		ldso.base = laddr(&ldso, 0);
	} else {
		ldso.base = base;
	}
	Ehdr *ehdr = __ehdr_start ? (void *)__ehdr_start : (void *)ldso.base;
	ldso.name = ldso.shortname = "libc.so";
	ldso.phnum = ehdr->e_phnum;
	ldso.phdr = laddr(&ldso, ehdr->e_phoff);
	ldso.phentsize = ehdr->e_phentsize;
	search_vec(auxv, &ldso_page_size, AT_PAGESZ);
	kernel_mapped_dso(&ldso);
	decode_dyn(&ldso);

	if (DL_FDPIC) makefuncdescs(&ldso);

	/* Prepare storage for to save clobbered REL addends so they
	 * can be reused in stage 3. There should be very few. If
	 * something goes wrong and there are a huge number, abort
	 * instead of risking stack overflow. */
	size_t dyn[DYN_CNT];
	decode_vec(ldso.dynv, dyn, DYN_CNT);
	size_t *rel = laddr(&ldso, dyn[DT_REL]);
	size_t rel_size = dyn[DT_RELSZ];
	size_t symbolic_rel_cnt = 0;
	apply_addends_to = rel;
	for (; rel_size; rel+=2, rel_size-=2*sizeof(size_t))
		if (!IS_RELATIVE(rel[1], ldso.syms)) symbolic_rel_cnt++;
	if (symbolic_rel_cnt >= ADDEND_LIMIT) a_crash();
	size_t addends[symbolic_rel_cnt+1];
	saved_addends = addends;

	dso_ns[0].head = &ldso;
	dso_ns[0].syms_head = &ldso;
	reloc_all(&ldso);

	ldso.relocated = 0;

	/* Call dynamic linker stage-2b, __dls2b, looking it up
	 * symbolically as a barrier against moving the address
	 * load across the above relocation processing. */
	struct symdef dls2b_def = find_sym(&ldso, "__dls2b", 0);
	if (DL_FDPIC) ((stage3_func)&ldso.funcdescs[dls2b_def.sym-ldso.syms])(sp, auxv);
	else ((stage3_func)laddr(&ldso, dls2b_def.sym->st_value))(sp, auxv);
}

/* Stage 2b sets up a valid thread pointer, which requires relocations
 * completed in stage 2, and on which stage 3 is permitted to depend.
 * This is done as a separate stage, with symbolic lookup as a barrier,
 * so that loads of the thread pointer and &errno can be pure/const and
 * thereby hoistable. */

void __dls2b(size_t *sp, size_t *auxv)
{
	/* Setup early thread pointer in builtin_tls for ldso/libc itself to
	 * use during dynamic linking. If possible it will also serve as the
	 * thread pointer at runtime. */
	search_vec(auxv, &__hwcap, AT_HWCAP);
	search_vec(auxv, &__hwcap2, AT_HWCAP2);
	search_vec(auxv, &__hwcap3, AT_HWCAP3);
	search_vec(auxv, &__hwcap4, AT_HWCAP4);
	libc.auxv = auxv;
	libc.tls_size = sizeof builtin_tls;
	libc.tls_align = tls_align;
	if (__init_tp(__copy_tls((void *)builtin_tls)) < 0) {
		a_crash();
	}

	struct symdef dls3_def = find_sym(&ldso, "__dls3", 0);
	if (DL_FDPIC) ((stage3_func)&ldso.funcdescs[dls3_def.sym-ldso.syms])(sp, auxv);
	else ((stage3_func)laddr(&ldso, dls3_def.sym->st_value))(sp, auxv);
}

/* Stage 3 of the dynamic linker is called with the dynamic linker/libc
 * fully functional. Its job is to load (if not already loaded) and
 * process dependencies and relocations for the main application and
 * transfer control to its entry point. */

void __dls3(size_t *sp, size_t *auxv)
{
	static struct dso app, vdso;
	size_t aux[AUX_CNT];
	size_t i;
	char *env_preload=0;
	const char *env_audit=0;
	char *replace_argv0=0;
	size_t vdso_base;
	int argc = *sp;
	char **argv = (void *)(sp+1);
	char **argv_orig = argv;
	char **envp = argv+argc+1;

	/* Find aux vector just past environ[] and use it to initialize
	 * global data that may be needed before we can make syscalls. */
	__environ = envp;
	decode_vec(auxv, aux, AUX_CNT);
	search_vec(auxv, &__sysinfo, AT_SYSINFO);
	__pthread_self()->sysinfo = __sysinfo;
	libc.page_size = aux[AT_PAGESZ];
	libc.secure = ((aux[0]&0x7800)!=0x7800 || aux[AT_UID]!=aux[AT_EUID]
		|| aux[AT_GID]!=aux[AT_EGID] || aux[AT_SECURE]);

	/* Only trust user/env if kernel says we're not suid/sgid */
	if (!libc.secure) {
		env_path = getenv("LD_LIBRARY_PATH");
		env_preload = getenv("LD_PRELOAD");
		env_audit = getenv("LD_AUDIT");
		parse_ld_debug(getenv("LD_DEBUG"), getenv("LD_DEBUG_OUTPUT"));
	} else {
		scrub_secure_env(envp);
	}
	parse_tls_surplus();
	__init_ssp((void *)aux[AT_RANDOM]);

	const char *trace_env = getenv("LD_TRACE_LOADED_OBJECTS");
	if (trace_env && *trace_env) ldd_mode = 1;
	const char *bind_now_env = getenv("LD_BIND_NOW");
	if (bind_now_env && *bind_now_env) env_bind_now = 1;

	/* Activate error handler function */
	error = error_impl;
	set_errno = set_errno_impl;

	/* If the main program was already loaded by the kernel,
	 * AT_PHDR will point to some location other than the dynamic
	 * linker's program headers. */
	int kernel_mapped = (aux[AT_PHDR] != (size_t)ldso.phdr);
	int has_interp = 0;
	if (kernel_mapped) {
		size_t interp_off = 0;
		size_t tls_image = 0;
		/* Find load address of the main program, via AT_PHDR vs PT_PHDR. */
		Phdr *phdr = app.phdr = (void *)aux[AT_PHDR];
		app.phnum = aux[AT_PHNUM];
		app.phentsize = aux[AT_PHENT];
		for (i=aux[AT_PHNUM]; i; i--, phdr=(void *)((char *)phdr + aux[AT_PHENT])) {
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
			ldso.name = laddr(&app, interp_off);
			has_interp = 1;
			if (ldd_mode)
				dprintf(1, "\t%s (%p)\n", ldso.name, ldso.base);
		}
		if ((aux[0] & (1UL<<AT_EXECFN))
		    && strncmp((char *)aux[AT_EXECFN], "/proc/", 6))
			app.name = (char *)aux[AT_EXECFN];
		else
			app.name = argv[0];
		kernel_mapped_dso(&app);
	} else {
		int fd;
		char *ldname = argv[0];
		size_t l = strlen(ldname);
		if (l >= 3 && !strcmp(ldname+l-3, "ldd")) ldd_mode = 1;
		argv++;
		while (argv[0] && argv[0][0]=='-' && argv[0][1]=='-') {
			char *opt = argv[0]+2;
			*argv++ = (void *)-1;
			if (!*opt) {
				break;
			} else if (!memcmp(opt, "list", 5)) {
				ldd_mode = 1;
			} else if (!memcmp(opt, "library-path", 12)) {
				if (opt[12]=='=') env_path = opt+13;
				else if (opt[12]) *argv = 0;
				else if (*argv) env_path = *argv++;
			} else if (!memcmp(opt, "preload", 7)) {
				if (opt[7]=='=') env_preload = opt+8;
				else if (opt[7]) *argv = 0;
				else if (*argv) env_preload = *argv++;
			} else if (!memcmp(opt, "argv0", 5)) {
				if (opt[5]=='=') replace_argv0 = opt+6;
				else if (opt[5]) *argv = 0;
				else if (*argv) replace_argv0 = *argv++;
			} else {
				argv[0] = 0;
			}
		}
		argv[-1] = (void *)(argc - (argv-argv_orig));
		if (!argv[0]) {
			dprintf(2, "musl libc (" LDSO_ARCH ")\n"
				"Version %s\n"
				"Dynamic Program Loader\n"
				"Usage: %s [options] [--] pathname%s\n",
				__libc_version, ldname,
				ldd_mode ? "" : " [args]");
			_exit(1);
		}
		fd = open(argv[0], O_RDONLY);
		if (fd < 0) {
			dprintf(2, "%s: cannot load %s: %s\n", ldname, argv[0], strerror(errno));
			_exit(1);
		}
		Ehdr *ehdr = map_library(fd, &app);
		if (!ehdr) {
			struct stat fst;
			Ehdr seh;
			int is_stat = 0;
			if (ldd_mode && fstat(fd, &fst) == 0 && S_ISREG(fst.st_mode)
			    && pread(fd, &seh, sizeof seh, 0) == sizeof seh
			    && memcmp(seh.e_ident, ELFMAG, SELFMAG) == 0
			    && seh.e_ident[EI_CLASS] == LDCACHE_ELF_CLASS
			    && seh.e_ident[EI_DATA] == (__BYTE_ORDER == __LITTLE_ENDIAN ? ELFDATA2LSB : ELFDATA2MSB)
#ifdef LDCACHE_ELF_MACHINE
			    && seh.e_machine == LDCACHE_ELF_MACHINE
#endif
			    && (seh.e_type == ET_EXEC || seh.e_type == ET_DYN)
			    && seh.e_phentsize >= sizeof(Phdr)
			    && seh.e_phnum > 0
			    && seh.e_phnum <= SIZE_MAX / seh.e_phentsize) {
				size_t psz = (size_t)seh.e_phentsize * seh.e_phnum;
				if (seh.e_phoff <= (uint64_t)fst.st_size
				    && psz <= (uint64_t)fst.st_size - seh.e_phoff) {
					Phdr *sph0 = malloc(psz);
					if (sph0 && pread(fd, sph0, psz, seh.e_phoff) == (ssize_t)psz) {
						size_t nload = 0;
						int hd = 0;
						for (size_t k = 0; k < seh.e_phnum; k++) {
							Phdr *sph = (void *)((char *)sph0 + k * seh.e_phentsize);
							if (sph->p_type == PT_LOAD) nload++;
							else if (sph->p_type == PT_DYNAMIC) hd = 1;
						}
						if (nload > 0 && !hd) is_stat = 1;
					}
					free(sph0);
				}
			}
			close(fd);
			if (is_stat) {
				dprintf(1, "\tstatically linked\n");
				_exit(0);
			}
			dprintf(2, "%s: %s: Not a valid dynamic program\n", ldname, argv[0]);
			_exit(1);
		}
		close(fd);
		ldso.name = ldname;
		app.name = argv[0];
		aux[AT_ENTRY] = (size_t)laddr(&app, ehdr->e_entry);
		aux[AT_PHDR] = (size_t)app.phdr;
		aux[AT_PHNUM] = app.phnum;
		aux[AT_PHENT] = app.phentsize;
		aux[AT_BASE] = (size_t)ldso.base;
		for (size_t *av = auxv; av[0]; av += 2) {
			switch (av[0]) {
			case AT_PHDR:  av[1] = aux[AT_PHDR];  break;
			case AT_PHNUM: av[1] = aux[AT_PHNUM]; break;
			case AT_PHENT: av[1] = aux[AT_PHENT]; break;
			case AT_ENTRY: av[1] = aux[AT_ENTRY]; break;
			case AT_BASE:  av[1] = aux[AT_BASE];  break;
			}
		}
		/* Find the name that would have been used for the dynamic
		 * linker had ldd not taken its place. */
		if (ldd_mode) {
			for (i=0; i<app.phnum; i++) {
				if (app.phdr[i].p_type == PT_INTERP) {
					ldso.name = laddr(&app, app.phdr[i].p_vaddr);
					has_interp = 1;
				}
			}
		}
	}
	if (app.tls.size) {
		app.tls_id = tls_cnt = 1;
		app.static_tls = 1;
#ifdef TLS_ABOVE_TP
		app.tls.offset = GAP_ABOVE_TP;
		app.tls.offset += (-GAP_ABOVE_TP + (uintptr_t)app.tls.image)
			& (app.tls.align-1);
		tls_offset = app.tls.offset + app.tls.size;
#else
		tls_offset = app.tls.offset = app.tls.size
			+ ( -((uintptr_t)app.tls.image + app.tls.size)
			& (app.tls.align-1) );
#endif
		app_tls_slot.mod = app.tls;
		app_tls_slot.mod.next = 0;
		app_tls_slot.id = 1;
		app_tls_slot.alloc_size = app.tls.size;
		app_tls_slot.alloc_align = app.tls.align;
		app_tls_slot.in_use = 1;
		app_tls_slot.owner = &app;
		libc.tls_head = tls_tail = &app_tls_slot.mod;
		tls_slots_head = tls_slots_tail = &app_tls_slot;
		tls_align = MAXP2(tls_align, app.tls.align);
	}
#ifdef TLS_ABOVE_TP
	if (tls_offset < GAP_ABOVE_TP)
		tls_offset = GAP_ABOVE_TP;
#endif
	decode_dyn(&app);
	if (ldd_mode && !kernel_mapped) {
		if (!has_interp) {
			int has_needed = 0;
			for (i=0; app.dynv[i]; i+=2) {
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
			dprintf(1, "\t%s (%p)\n", ldso.name, ldso.base);
		}
	}
	if (DL_FDPIC) {
		makefuncdescs(&app);
		if (!app.loadmap) {
			app.loadmap = (void *)&app_dummy_loadmap;
			app.loadmap->nsegs = 1;
			app.loadmap->segs[0].addr = (size_t)app.map;
			app.loadmap->segs[0].p_vaddr = (size_t)app.map
				- (size_t)app.base;
			app.loadmap->segs[0].p_memsz = app.map_len;
		}
		argv[-3] = (void *)app.loadmap;
	}

	/* Initial dso chain consists only of the app. */
	app_dso = &app;
	{
		size_t app_init_v = 0, app_fini_v = 0;
		if (search_vec(app.dynv, &app_init_v, DT_INIT) && app_init_v)
			libc.app_dt_init = fpaddr(&app, app_init_v);
		if (search_vec(app.dynv, &app_fini_v, DT_FINI) && app_fini_v)
			libc.app_dt_fini = fpaddr(&app, app_fini_v);
	}
	dso_ns[0].active = 1;
	dso_ns[0].head = dso_ns[0].tail = dso_ns[0].syms_head = dso_ns[0].syms_tail = &app;

	/* Donate unused parts of app and library mapping to malloc */
	reclaim_gaps(&app);
	reclaim_gaps(&ldso);

	parse_versions(&ldso);
	parse_versions(&app);

	dls_argc = (int)(uintptr_t)argv[-1];
	dls_argv = argv;

	if (!ldd_mode) {
		if (env_audit) load_audit_list(env_audit, 0, 0);
		if (app.dt_audit) load_audit_list(app.dt_audit, &app, 1);
		if (app.dt_depaudit) load_audit_list(app.dt_depaudit, &app, 1);
		audit_activity(LM_ID_BASE, LA_ACT_ADD);
		audit_objopen_dso(&app);
	}

	/* Load preload/needed libraries, add symbols to global namespace. */
	ldso.deps = (struct dso **)no_deps;
	ldso.bfs_built = 1;
	ldso.ver_checked = 1;
	if (env_preload) load_preload(env_preload);
 	load_deps(&app);
	if (ldso_referenced && !ldso.prev)
		attach_ldso_to_base_ns();
	for (struct dso *p=dso_ns[0].head; p; p=p->next) {
		p->in_syms = 1;
		p->nodelete = 1;
	}
	rebuild_syms(&dso_ns[0]);

	/* Attach to vdso, if provided by the kernel, last so that it does
	 * not become part of the global namespace.  */
	if (search_vec(auxv, &vdso_base, AT_SYSINFO_EHDR) && vdso_base) {
		Ehdr *ehdr = (void *)vdso_base;
		Phdr *phdr = vdso.phdr = (void *)(vdso_base + ehdr->e_phoff);
		vdso.phnum = ehdr->e_phnum;
		vdso.phentsize = ehdr->e_phentsize;
		for (i=ehdr->e_phnum; i; i--, phdr=(void *)((char *)phdr + ehdr->e_phentsize)) {
			if (phdr->p_type == PT_DYNAMIC)
				vdso.dynv = (void *)(vdso_base + phdr->p_offset);
			if (phdr->p_type == PT_LOAD)
				vdso.base = (void *)(vdso_base - phdr->p_vaddr + phdr->p_offset);
		}
		vdso.name = "";
		vdso.shortname = "linux-gate.so.1";
		vdso.relocated = 1;
		vdso.deps = (struct dso **)no_deps;
		decode_dyn(&vdso);
		parse_versions(&vdso);
		vdso.prev = dso_ns[0].tail;
		dso_ns[0].tail->next = &vdso;
		dso_ns[0].tail = &vdso;
		if (!ldd_mode) audit_objopen_dso(&vdso);
		if (ldd_mode) {
			const char *vdso_name = vdso.soname ? vdso.soname : "linux-vdso.so.1";
			dprintf(1, "\t%s (%p)\n", vdso_name, (void *)vdso_base);
		}
	}
	if (ldd_mode) _exit(0);

	for (struct dso *p = &app; p; p = p->next)
		check_verneed(p);
	if (ldso_fail && !ldd_mode) _exit(127);

	for (i=0; app.dynv[i]; i+=2) {
		if (!DT_DEBUG_INDIRECT && app.dynv[i]==DT_DEBUG)
			app.dynv[i+1] = (size_t)&debug;
		if (DT_DEBUG_INDIRECT && app.dynv[i]==DT_DEBUG_INDIRECT) {
			size_t *ptr = (size_t *) app.dynv[i+1];
			*ptr = (size_t)&debug;
		}
		if (app.dynv[i]==DT_DEBUG_INDIRECT_REL) {
			size_t *ptr = (size_t *)((size_t)&app.dynv[i] + app.dynv[i+1]);
			*ptr = (size_t)&debug;
		}
	}

	/* This must be done before final relocations, since it calls
	 * malloc, which may be provided by the application. Calling any
	 * application code prior to the jump to its entry point is not
	 * valid in our model and does not work with FDPIC, where there
	 * are additional relocation-like fixups that only the entry point
	 * code can see to perform. */
	main_ctor_queue = queue_ctors(&app);

	/* Initial TLS must also be allocated before final relocations
	 * might result in calloc being a call to application code. */
	__rseq_init_layout(aux);
	tls_align = MAXP2(tls_align, norm_tls_align(__rseq_align));
	tls_align = MAXP2(tls_align, norm_tls_align(2 * sizeof(void *)));
	tls_align = MAXP2(tls_align, norm_tls_align(__alignof__(struct { long long __ll; long double __ld; })));
	static_tls_offset = tls_offset;
	static_tls_limit = (static_tls_surplus <= SIZE_MAX - static_tls_offset)
		? static_tls_offset + static_tls_surplus
		: SIZE_MAX;
	update_tls_size();
	dtv_installed_cnt = tls_cnt;
	if (ld_debug_mask & D_TLS)
		ld_dbg(D_TLS, "initial TLS: static_offset=%zu surplus=%zu (%s) limit=%zu tls_size=%zu",
			static_tls_offset, static_tls_surplus, tls_surplus_note,
			static_tls_limit, libc.tls_size);
	void *initial_tls = builtin_tls;
	if (libc.tls_size > sizeof builtin_tls || tls_align > MIN_TLS_ALIGN || __rseq_tail > 0) {
		initial_tls = calloc(libc.tls_size, 1);
		if (!initial_tls) {
			dprintf(2, "%s: Error getting %zu bytes thread-local storage: %m\n",
				argv[0], libc.tls_size);
			_exit(127);
		}
	}

	/* Setup initial TLS and stack guard prior to relocations so IFUNC
	 * resolvers have valid TCB/canary, while refreshing each object's
	 * static TLS image after Pass 1 relocations. */
	if (initial_tls != builtin_tls) {
		if (__init_tp(__copy_tls(initial_tls)) < 0) {
			a_crash();
		}
	} else {
		size_t tmp_tls_size = libc.tls_size;
		pthread_t self = __pthread_self();
		/* Temporarily set the tls size to the full size of
		 * builtin_tls so that __copy_tls will use the same layout
		 * as it did for before. Then check, just to be safe. */
		libc.tls_size = sizeof builtin_tls;
		if (__copy_tls((void*)builtin_tls) != self) a_crash();
		libc.tls_size = tmp_tls_size;
	}
	__init_ssp((void *)aux[AT_RANDOM]);
	__rseq_register_main();
	initial_tls_ready = 1;

	/* Populate __libc_stack_end prior to relocations and PT_GNU_RELRO so
	 * executables with COPY relocations in read-only segments receive the
	 * stack pointer safely before RELRO protection is applied. */
	{
		extern void *__libc_stack_end;
		__libc_stack_end = (void *)(argv - 1);
	}

	/* The main program must be relocated LAST since it may contain
	 * copy relocations which depend on libraries' relocations. */
	reloc_all(app.next);
	reloc_all(&app);
	reloc_one(&ldso);
	adjust_dyn_ptrs(&ldso);

	if (ldso_fail) _exit(127);
	if (ldd_mode) _exit(0);

	/* Determine if malloc was interposed by a replacement implementation
	 * so that calloc and the memalign family can harden against the
	 * possibility of incomplete replacement. */
	if (find_sym(dso_ns[0].head, "malloc", 1).dso != &ldso)
		__malloc_replaced = 1;
	if (find_sym(dso_ns[0].head, "aligned_alloc", 1).dso != &ldso)
		__aligned_alloc_replaced = 1;

	/* Switch to runtime mode: any further failures in the dynamic
	 * linker are a reportable failure rather than a fatal startup
	 * error. */
	runtime = 1;

	debug.r_version = 1;
	debug.r_brk = (size_t)dl_debug_state;
	debug.r_map = (void *)dso_ns[0].head;
	debug.r_ldbase = (size_t)ldso.base;
	debug.r_state = RT_CONSISTENT;
	_dl_debug_state();

	audit_activity(LM_ID_BASE, LA_ACT_CONSISTENT);
	audit_preinit();

	if (replace_argv0) argv[0] = replace_argv0;
	dls_argc = (int)(uintptr_t)argv[-1];
	dls_argv = argv;

	errno = 0;

	CRTJMP((void *)aux[AT_ENTRY], argv-1);
	for(;;);
}

static void prepare_lazy(struct dso *p)
{
	size_t dyn[DYN_CNT], n;
	decode_vec(p->dynv, dyn, DYN_CNT);
	if (env_bind_now || dyn[DT_BIND_NOW] || (p->flags & DF_BIND_NOW) || (p->flags1 & DF_1_NOW))
		return;
	n = dyn[DT_RELSZ]/2 + dyn[DT_RELASZ]/3 + dyn[DT_PLTRELSZ]/2 + 1;
	if (NEED_MIPS_GOT_RELOCS) {
		size_t j=0; search_vec(p->dynv, &j, DT_MIPS_GOTSYM);
		size_t i=0; search_vec(p->dynv, &i, DT_MIPS_SYMTABNO);
		n += i-j;
	}
	p->lazy = calloc(n, 3*sizeof(size_t));
	if (!p->lazy) {
		error("Error preparing lazy relocation for %s: %m", p->name);
		longjmp(*rtld_fail, 1);
	}
	p->lazy_next = lazy_head;
	lazy_head = p;
}

static void *addr2dso(size_t a);

static void *dlopen_ns(Lmid_t nsid, const char *file, int mode, int caller_detect, void *ra)
{
	struct dso *volatile p, *orig_tail, *orig_lazy_head, *next;
	struct dso_ns *volatile ns = 0;
	struct tls_module *orig_tls_tail;
	size_t orig_tls_cnt, orig_tls_offset, orig_tls_align;
	size_t orig_static_tls_offset;
	size_t i;
	int cs;
	jmp_buf jb;
	jmp_buf *volatile saved_rtld_fail = rtld_fail;
	struct dso **volatile ctor_queue = 0;
	int volatile was_empty = 0;
	int volatile add_notified = 0;
	int volatile self_owns_wrlock = 0;

	if (!caller_detect && nsid == LM_ID_BASE && !file)
		return dso_ns[LM_ID_BASE].head;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	self_owns_wrlock = (audit_wrlock_owner && audit_wrlock_owner == __pthread_self());
	if (!self_owns_wrlock) {
		pthread_rwlock_wrlock(&lock);
		__inhibit_ptc();
		audit_wrlock_owner = __pthread_self();
	}

	if (caller_detect) {
		struct dso *caller = ra ? addr2dso((size_t)ra) : 0;
		nsid = caller ? caller->nsid : LM_ID_BASE;
		if (!file) {
			p = dso_ns[nsid].head;
			if (!self_owns_wrlock) {
				audit_wrlock_owner = 0;
				__release_ptc();
				pthread_rwlock_unlock(&lock);
			}
			pthread_setcancelstate(cs, 0);
			return p;
		}
	}

	debug.r_state = RT_ADD;
	_dl_debug_state();

	p = 0;
	if (shutting_down) {
		error("Cannot dlopen while program is exiting.");
		goto end;
	}
	if (nsid == LM_ID_NEWLM) {
		Lmid_t free_ns = -1;
		for (Lmid_t k = 1; k < DL_NS_MAX; k++) {
			if (!dso_ns[k].active && !dso_ns[k].reserved) {
				free_ns = k;
				break;
			}
		}
		if (free_ns < 0) {
			error("No free dynamic linker namespaces");
			goto end;
		}
		nsid = free_ns;
	} else {
		if (nsid < 0 || nsid >= TOTAL_NS_MAX || !dso_ns[nsid].active
		    || (!caller_detect && (nsid >= DL_NS_MAX || dso_ns[nsid].reserved))) {
			error("Invalid namespace %ld", (long)nsid);
			goto end;
		}
	}
	ns = &dso_ns[nsid];
	was_empty = !ns->head;
	orig_tls_tail = tls_tail;
	orig_tls_cnt = tls_cnt;
	orig_tls_offset = tls_offset;
	orig_tls_align = tls_align;
	orig_static_tls_offset = static_tls_offset;
	orig_lazy_head = lazy_head;
	orig_tail = ns->tail;
	noload = mode & RTLD_NOLOAD;

	rtld_fail = &jb;
	if (setjmp(*rtld_fail)) {
		/* Clean up anything new that was (partially) loaded */
		for (p = ns->head; p; p = p->next) {
			if (p->tmp_syms) {
				p->in_syms = 0;
				p->tmp_syms = 0;
			}
		}
		struct dso *first_new = orig_tail ? orig_tail->next : ns->head;
		int any_opened = 0;
		for (p = first_new; p; p = p->next) {
			if (p->audit_opened_mask) {
				any_opened = 1;
				break;
			}
		}
		if (any_opened && nsid < DL_NS_MAX) {
			audit_activity(nsid, LA_ACT_DELETE);
			for (p = first_new; p; p = p->next)
				audit_objclose_dso(p);
		}
		ns->tail = orig_tail;
		if (orig_tail) orig_tail->next = 0;
		else {
			ns->head = 0;
			ns->active = 0;
		}
		rebuild_syms(ns);
		for (p=first_new; p; p=next) {
			next = p->next;
			if (p == &ldso) {
				ldso.prev = ldso.next = 0;
				continue;
			}
			if (p->tls_id > 0 && p->tls_id <= orig_tls_cnt)
				release_tls_slot(p->tls_id, orig_tls_offset);
			while (p->td_index) {
				void *tmp = p->td_index->next;
				free(p->td_index);
				p->td_index = tmp;
			}
			free(p->tls_runtime_buf);
			free(p->sym_deps);
			free(p->funcdescs);
			if (p->rpath != p->rpath_orig)
				free(p->rpath);
			free(p->origin);
			free(p->verinfo);
			free(p->deps);
			unmap_library(p);
			free(p);
		}
		free(ctor_queue);
		ctor_queue = 0;
		if (!orig_tls_tail) {
			for (struct tls_slot *s = tls_slots_head, *sn; s; s = sn) {
				sn = s->next;
				if (s != &app_tls_slot) free(s);
			}
			tls_slots_head = tls_slots_tail = 0;
			libc.tls_head = tls_tail = 0;
		} else {
			struct tls_slot *last = container_of(orig_tls_tail, struct tls_slot, mod);
			for (struct tls_slot *s = last->next, *sn; s; s = sn) {
				sn = s->next;
				if (s != &app_tls_slot) free(s);
			}
			last->next = 0;
			tls_slots_tail = last;
			tls_tail = orig_tls_tail;
			tls_tail->next = 0;
		}
		tls_cnt = orig_tls_cnt;
		tls_offset = orig_tls_offset;
		tls_align = orig_tls_align;
		static_tls_offset = orig_static_tls_offset;
		lazy_head = orig_lazy_head;
		p = 0;
		goto end;
	} else {
		if (!noload && nsid < DL_NS_MAX && !dso_ns[nsid].reserved && nauditors > 0) {
			audit_activity(nsid, LA_ACT_ADD);
			add_notified = 1;
		}
		struct dso *nb = ns->head ? ns->head : dso_ns[0].head;
		p = load_library(file, nb, nsid);
	}

	if (!p) {
		error(noload ?
			"Library %s is not already loaded" :
			"Error loading shared library %s: %m",
			file);
		goto end;
	}

	/* First load handling */
	load_deps(p);
	if (nsid == LM_ID_BASE && ldso_referenced && !ldso.prev)
		attach_ldso_to_base_ns();
	extend_bfs_deps(p);
	struct dso *first_new = orig_tail ? orig_tail->next : ns->head;
	for (struct dso *q = first_new; q; q = q->next)
		check_verneed(q);
	if (!p->ver_checked)
		check_verneed(p);
	if (mode & RTLD_DEEPBIND) {
		for (struct dso *q = first_new; q; q = q->next)
			q->deep_scope = p;
	}
	pthread_mutex_lock(&init_fini_lock);
	int constructed = p->constructed;
	pthread_mutex_unlock(&init_fini_lock);
	if (!constructed) ctor_queue = queue_ctors(p);
	if (!p->relocated && (mode & RTLD_LAZY)) {
		prepare_lazy(p);
		for (i=0; p->deps[i]; i++)
			if (!p->deps[i]->relocated)
				prepare_lazy(p->deps[i]);
	}
	if (!p->relocated || (mode & RTLD_GLOBAL) || (nsid > 0 && was_empty) || (p->flags1 & DF_1_GLOBAL)) {
		/* Make new symbols visible in namespace scope temporarily
		 * during relocation; non-global entries are reverted below. */
		if ((p != &ldso || nsid == LM_ID_BASE) && !p->in_syms) {
			p->in_syms = 1;
			p->tmp_syms = 1;
		}
		for (i=0; p->deps[i]; i++) {
			struct dso *dep = p->deps[i];
			if (dep == &ldso && nsid != LM_ID_BASE) continue;
			if (!dep->in_syms) {
				dep->in_syms = 1;
				dep->tmp_syms = 1;
			}
		}
		rebuild_syms(ns);
	}
	if (!p->relocated) {
		reloc_all(p);
	}

	/* Revert RTLD_LOCAL additions unless promoted by RTLD_GLOBAL,
	 * DF_1_GLOBAL, or initial secondary-namespace root scope. */
	for (struct dso *q = ns->head; q; q = q->next) {
		if (q->tmp_syms) {
			q->tmp_syms = 0;
			if (!(mode & RTLD_GLOBAL) && !(q->flags1 & DF_1_GLOBAL)
			    && !(nsid > 0 && was_empty))
				q->in_syms = 0;
		}
	}
	rebuild_syms(ns);

	/* Processing of deferred lazy relocations must not happen until
	 * the new libraries are committed; otherwise we could end up with
	 * relocations resolved to symbol definitions that get removed. */
	redo_lazy_relocs();

	int need_tls_install = 0;
	for (struct dso *q = first_new; q; q = q->next) {
		if (q->tls_id > 0) {
			need_tls_install = 1;
			break;
		}
	}
	update_tls_size();
	if (need_tls_install) {
		uintptr_t *newdtv_slab = 0;
		if (tls_cnt > dtv_installed_cnt) {
			size_t nth = (size_t)libc.threads_minus_1 + 1;
			newdtv_slab = calloc(nth * (tls_cnt + 1), sizeof(uintptr_t));
			if (!newdtv_slab) {
				error("Out of memory allocating DTV");
				longjmp(*rtld_fail, 1);
			}
		}
		install_new_tls(newdtv_slab);
	}
	p->direct_opencount++;
	if ((mode & RTLD_NODELETE) || (p->flags1 & DF_1_NODELETE)
	    || (p->tls.image && p->static_tls))
		p->nodelete = 1;
	for (struct dso *q = first_new; q; q = q->next) {
		if ((q->flags1 & DF_1_NODELETE) || (q->tls.image && q->static_tls))
			q->nodelete = 1;
	}
	if (ns->head) ns->active = 1;
	orig_tail = ns->tail;
end:
	rtld_fail = saved_rtld_fail;
	debug.r_state = RT_CONSISTENT;
	_dl_debug_state();
	if (p) gencnt++;
	if (!self_owns_wrlock) {
		audit_wrlock_owner = 0;
		__release_ptc();
		pthread_rwlock_unlock(&lock);
		if (add_notified || (p && !noload && nsid < DL_NS_MAX
		    && !dso_ns[nsid].reserved && nauditors > 0))
			audit_activity(nsid, LA_ACT_CONSISTENT);
	}
	if (ctor_queue) {
		do_init_fini(ctor_queue);
		free(ctor_queue);
	}
	pthread_setcancelstate(cs, 0);
	return p;
}

void *dlopen(const char *file, int mode)
{
	return dlopen_ns(LM_ID_BASE, file, mode, 1, __builtin_return_address(0));
}

void *dlmopen(Lmid_t nsid, const char *file, int mode)
{
	if (nsid == LM_ID_BASE)
		return dlopen_ns(LM_ID_BASE, file, mode, 0, 0);
	if (!file) {
		error("Invalid namespace (NULL file)");
		return 0;
	}
	if (mode & RTLD_GLOBAL) {
		error("Invalid mode (RTLD_GLOBAL not allowed with dlmopen)");
		return 0;
	}
	if (!(mode & (RTLD_LAZY | RTLD_NOW))) {
		error("Invalid mode (neither RTLD_LAZY nor RTLD_NOW specified)");
		return 0;
	}
	if (nsid != LM_ID_NEWLM && (nsid < 0 || nsid >= DL_NS_MAX)) {
		error("Invalid namespace %ld", (long)nsid);
		return 0;
	}
	return dlopen_ns(nsid, file, mode, 0, 0);
}

static void dlclose_dfs_order(struct dso *q, struct dso **out, size_t *out_cnt)
{
	if (!q || q->mark || !q->unloading) return;
	q->mark = 1;
	if (q->deps) {
		for (size_t i = 0; i < q->ndeps_direct; i++)
			dlclose_dfs_order(q->deps[i], out, out_cnt);
	}
	for (size_t i = 0; i < q->nsym_deps; i++)
		dlclose_dfs_order(q->sym_deps[i], out, out_cnt);
	out[(*out_cnt)++] = q;
}

static void dlclose_fini_dso(struct dso *p)
{
	size_t dyn[DYN_CNT];
	decode_vec(p->dynv, dyn, DYN_CNT);
	if (dyn[0] & (1<<DT_FINI_ARRAY)) {
		size_t n = dyn[DT_FINI_ARRAYSZ]/sizeof(size_t);
		size_t *fn = (size_t *)laddr(p, dyn[DT_FINI_ARRAY])+n;
		if (n && (ld_debug_mask & D_FILES))
			ld_dbg(D_FILES, "calling fini_array (%zu): %s", n, p->name);
		while (n--) ((void (*)(void))*--fn)();
	}
#ifndef NO_LEGACY_INITFINI
	if ((dyn[0] & (1<<DT_FINI)) && dyn[DT_FINI]) {
		if (ld_debug_mask & D_FILES)
			ld_dbg(D_FILES, "calling fini: %s", p->name);
		fpaddr(p, dyn[DT_FINI])();
	}
#endif
	if (p->map && p->map_len)
		__cxa_finalize_range((uintptr_t)p->map, p->map_len);
}

int dlclose(void *h)
{
	int cs;
	struct dso *target, *q;
	struct dso_ns *ns;
	size_t total = 0, nunload = 0, i;
	struct dso **work = 0, **batch = 0;
	unsigned long my_gen = 0;
	Lmid_t saved_nsid = -1;
	int closed_batch = 0;
	int self_owns_wrlock = 0;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	self_owns_wrlock = (audit_wrlock_owner && audit_wrlock_owner == __pthread_self());
	if (!self_owns_wrlock) {
		pthread_rwlock_wrlock(&lock);
		__inhibit_ptc();
		audit_wrlock_owner = __pthread_self();
	}

	if (__dl_invalid_handle(h)) {
		if (!self_owns_wrlock) {
			audit_wrlock_owner = 0;
			__release_ptc();
			pthread_rwlock_unlock(&lock);
		}
		pthread_setcancelstate(cs, 0);
		return -1;
	}
	target = h;
	saved_nsid = target->nsid;
	if (target->unloading && target->direct_opencount == 0 && !target->nodelete) {
		error("Library handle %p is already being unloaded", h);
		if (!self_owns_wrlock) {
			audit_wrlock_owner = 0;
			__release_ptc();
			pthread_rwlock_unlock(&lock);
		}
		pthread_setcancelstate(cs, 0);
		return -1;
	}
	if (target->direct_opencount > 0)
		target->direct_opencount--;
	if (target->direct_opencount > 0 || target->nodelete || target->unloading || !target->runtime_loaded)
		goto out_ok;

	ns = &dso_ns[target->nsid];
	for (q = ns->head; q; q = q->next) {
		q->mark = 0;
		total++;
	}
	if (!total) goto out_ok;

	work = calloc(total, sizeof *work);
	if (!work) goto out_ok;
	size_t qhead = 0, qtail = 0;
	for (q = ns->head; q; q = q->next) {
		int rooted = !q->runtime_loaded || q->nodelete || q->direct_opencount > 0
			|| (!q->unloading && q->map && q->map_len
			    && __has_tls_dtors_in_range((uintptr_t)q->map, q->map_len));
		if (rooted) {
			q->mark = 1;
			work[qtail++] = q;
		}
	}
	while (qhead < qtail) {
		struct dso *cur = work[qhead++];
		if (cur->deps) {
			for (i = 0; i < cur->ndeps_direct; i++) {
				struct dso *dep = cur->deps[i];
				if (dep && dep->nsid == target->nsid && !dep->mark) {
					dep->mark = 1;
					work[qtail++] = dep;
				}
			}
		}
		for (i = 0; i < cur->nsym_deps; i++) {
			struct dso *sdep = cur->sym_deps[i];
			if (sdep && sdep->nsid == target->nsid && !sdep->mark) {
				sdep->mark = 1;
				work[qtail++] = sdep;
			}
		}
	}
	for (q = ns->head; q; q = q->next) {
		if (!q->mark && !q->unloading && q->runtime_loaded && !q->nodelete)
			nunload++;
	}
	if (!nunload) {
		for (q = ns->head; q; q = q->next) q->mark = 0;
		free(work);
		goto out_ok;
	}

	my_gen = ++cur_unload_gen;
	batch = calloc(nunload, sizeof *batch);
	if (!batch) {
		for (q = ns->head; q; q = q->next) q->mark = 0;
		free(work);
		goto out_ok;
	}
	for (q = ns->head; q; q = q->next) {
		if (!q->mark && !q->unloading && q->runtime_loaded && !q->nodelete) {
			q->unloading = 1;
			q->unload_gen = my_gen;
		}
		q->mark = 0;
	}
	size_t post_cnt = 0;
	for (q = ns->head; q; q = q->next) {
		if (q->unloading && q->unload_gen == my_gen && q != target)
			dlclose_dfs_order(q, work, &post_cnt);
	}
	if (target->unloading && target->unload_gen == my_gen)
		dlclose_dfs_order(target, work, &post_cnt);
	for (i = 0; i < post_cnt; i++) {
		batch[i] = work[post_cnt - 1 - i];
		batch[i]->mark = 0;
	}
	free(work);
	/* Stable partition: normal objects destruct before DF_1_INITFIRST objects. */
	size_t ins = 0;
	for (i = 0; i < post_cnt; i++) {
		if (!(batch[i]->flags1 & DF_1_INITFIRST)) {
			if (i != ins) {
				struct dso *tmp = batch[i];
				memmove(batch + ins + 1, batch + ins, (i - ins) * sizeof *batch);
				batch[ins] = tmp;
			}
			ins++;
		}
	}
	if (nauditors > 0 && saved_nsid >= 0 && saved_nsid < DL_NS_MAX && !dso_ns[saved_nsid].reserved) {
		if (!self_owns_wrlock) {
			audit_wrlock_owner = 0;
			__release_ptc();
			pthread_rwlock_unlock(&lock);
		}
		audit_activity(saved_nsid, LA_ACT_DELETE);
		if (!self_owns_wrlock) {
			pthread_rwlock_wrlock(&lock);
			__inhibit_ptc();
			audit_wrlock_owner = __pthread_self();
		}
	}
	pthread_mutex_lock(&init_fini_lock);
	for (i = 0; i < post_cnt; i++) {
		int do_fini = batch[i]->constructed;
		batch[i]->constructed = 0;
		if (!do_fini) continue;
		while (batch[i]->ctor_visitor && batch[i]->ctor_visitor != __pthread_self())
			pthread_cond_wait(&ctor_cond, &init_fini_lock);
		batch[i]->ctor_visitor = __pthread_self();
		pthread_mutex_unlock(&init_fini_lock);
		if (!self_owns_wrlock) {
			audit_wrlock_owner = 0;
			__release_ptc();
			pthread_rwlock_unlock(&lock);
		}
		dlclose_fini_dso(batch[i]);
		if (!self_owns_wrlock) {
			pthread_rwlock_wrlock(&lock);
			__inhibit_ptc();
			audit_wrlock_owner = __pthread_self();
		}
		pthread_mutex_lock(&init_fini_lock);
		batch[i]->ctor_visitor = 0;
		pthread_cond_broadcast(&ctor_cond);
	}
	struct dso **fp = &fini_head;
	while (*fp) {
		if ((*fp)->unload_gen == my_gen) *fp = (*fp)->fini_next;
		else fp = &(*fp)->fini_next;
	}
	pthread_mutex_unlock(&init_fini_lock);

	if (nauditors > 0 && saved_nsid >= 0 && saved_nsid < DL_NS_MAX && !dso_ns[saved_nsid].reserved) {
		for (i = 0; i < post_cnt; i++)
			audit_objclose_dso(batch[i]);
	}
	closed_batch = 1;

	debug.r_state = RT_DELETE;
	_dl_debug_state();

	struct dso **lp = &lazy_head;
	while (*lp) {
		if ((*lp)->unload_gen == my_gen) *lp = (*lp)->lazy_next;
		else lp = &(*lp)->lazy_next;
	}
	ns = &dso_ns[saved_nsid];
	for (q = ns->head; q; q = q->next) {
		if (q->unload_gen == my_gen)
			q->in_syms = 0;
	}
	for (q = ns->head; q;) {
		struct dso *qn = q->next;
		if (q->unload_gen == my_gen) {
			if (q == ns->head && saved_nsid >= 0 && saved_nsid < DL_NS_MAX) {
				for (size_t k = 0; k < nauditors; k++)
					auditors[k].ns_cookie[saved_nsid] = q->audit_cookie[k];
			}
			if (q->prev) q->prev->next = q->next;
			else ns->head = q->next;
			if (q->next) q->next->prev = q->prev;
			else ns->tail = q->prev;
		}
		q = qn;
	}
	if (!ns->head) ns->active = 0;
	rebuild_syms(ns);

	int has_tls = 0;
	for (i = 0; i < post_cnt; i++) {
		if (batch[i]->tls_id > 0 && !batch[i]->static_tls) {
			has_tls = 1;
			break;
		}
	}
	if (has_tls) {
		sigset_t set;
		pthread_t self = __pthread_self(), td;
		__block_app_sigs(&set);
		__tl_lock();
		for (i = 0; i < post_cnt; i++) {
			size_t tid = batch[i]->tls_id;
			if (!tid || batch[i]->static_tls) continue;
			size_t j = 0;
			for (td = self; !j || td != self; j++, td = td->next) {
				if (td->dtv && (size_t)td->dtv[0] >= tid)
					td->dtv[tid] = 0;
			}
			release_tls_slot(tid, 0);
		}
		__tl_unlock();
		__restore_sigs(&set);
		for (i = 0; i < post_cnt; i++) {
			if (batch[i]->tls_id > 0 && !batch[i]->static_tls && (ld_debug_mask & D_TLS))
				ld_dbg(D_TLS, "reclaimed TLS module %s: modid=%zu", batch[i]->name, batch[i]->tls_id);
			free(batch[i]->tls_runtime_buf);
		}
	}

	for (i = 0; i < post_cnt; i++) {
		q = batch[i];
		if (ld_debug_mask & D_FILES)
			ld_dbg(D_FILES, "closing file=%s", q->name);
		while (q->td_index) {
			void *tmp = q->td_index->next;
			free(q->td_index);
			q->td_index = tmp;
		}
		free(q->sym_deps);
		free(q->funcdescs);
		if (q->rpath != q->rpath_orig)
			free(q->rpath);
		free(q->origin);
		free(q->verinfo);
		free(q->deps);
		unmap_library(q);
		free(q);
	}
	free(batch);
	gencnt_subs++;
	debug.r_state = RT_CONSISTENT;
	_dl_debug_state();

out_ok:
	if (!self_owns_wrlock) {
		audit_wrlock_owner = 0;
		__release_ptc();
		pthread_rwlock_unlock(&lock);
		if (closed_batch && nauditors > 0 && saved_nsid >= 0
		    && saved_nsid < DL_NS_MAX && !dso_ns[saved_nsid].reserved)
			audit_activity(saved_nsid, LA_ACT_CONSISTENT);
	}
	pthread_setcancelstate(cs, 0);
	return 0;
}

hidden int __dl_invalid_handle(void *h)
{
	struct dso *p;
	if (!h) {
		error("Invalid library handle %p", h);
		return 1;
	}
	for (int n = 0; n < TOTAL_NS_MAX; n++)
		for (p=dso_ns[n].head; p; p=p->next)
			if (h==p) return 0;
	error("Invalid library handle %p", (void *)h);
	return 1;
}

static void *addr2dso(size_t a)
{
	struct dso *p;
	size_t i;
	if (DL_FDPIC) for (int n = 0; n < TOTAL_NS_MAX; n++) {
		for (p=dso_ns[n].head; p; p=p->next) {
			i = count_syms(p);
			if (a-(size_t)p->funcdescs < i*sizeof(*p->funcdescs))
				return p;
		}
	}
	for (int n = 0; n < TOTAL_NS_MAX; n++) {
		for (p=dso_ns[n].head; p; p=p->next) {
			if (DL_FDPIC && p->loadmap) {
				for (i=0; i<p->loadmap->nsegs; i++) {
					if (a-p->loadmap->segs[i].p_vaddr
					    < p->loadmap->segs[i].p_memsz)
						return p;
				}
			} else {
				Phdr *ph = p->phdr;
				size_t phcnt = p->phnum;
				size_t entsz = p->phentsize;
				size_t base = (size_t)p->base;
				for (; phcnt--; ph=(void *)((char *)ph+entsz)) {
					if (ph->p_type != PT_LOAD) continue;
					if (a-base-ph->p_vaddr < ph->p_memsz)
						return p;
				}
				if (a-(size_t)p->map < p->map_len)
					return 0;
			}
		}
	}
	return 0;
}

static void *do_dlsym(struct dso *p, const char *s, const char *v, int has_ver, void *ra,
	int *is_ifunc, struct symdef *out_def, struct dso **out_caller)
{
	struct symver_req req = { .mode = SYMVER_DLSYM };
	struct symdef def = {0};
	struct dso *caller = 0;
	*is_ifunc = 0;
	if (out_def) *out_def = def;
	if (out_caller) *out_caller = 0;
	if (!s) {
		error("Invalid symbol name (NULL)");
		return 0;
	}
	if (has_ver) {
		if (!v) {
			error("undefined symbol: %s, version (null)", s);
			return 0;
		}
		req.mode = SYMVER_DLVSYM;
		req.name = v;
		req.hash = sysv_hash(v);
	}
	if (ld_debug_mask & D_SYMBOLS)
		ld_dbg(D_SYMBOLS, "dlsym lookup=%s ver=%s handle=%p",
			s, has_ver ? v : "(none)", (void *)p);
	if (ra && (nauditors > 0 || p == RTLD_DEFAULT || p == RTLD_NEXT))
		caller = addr2dso((size_t)ra);
	if (p == dso_ns[0].head) {
		def = find_sym_ns(LM_ID_BASE, s, 0, &req);
	} else if (p == RTLD_DEFAULT) {
		Lmid_t nsid = caller ? caller->nsid : LM_ID_BASE;
		if (caller && caller->deep_scope)
			def = find_sym_ver(caller->deep_scope, s, 0, 1, &req);
		if (!def.sym)
			def = find_sym_ns(nsid, s, 0, &req);
	} else if (p == RTLD_NEXT) {
		Lmid_t nsid = caller ? caller->nsid : LM_ID_BASE;
		if (caller && caller->deep_scope) {
			def = find_sym_deep_next(caller->deep_scope, caller, s, &req);
		} else {
			struct dso *start = caller ? caller : dso_ns[nsid].syms_head;
			if (start && start->in_syms && start->syms_next)
				def = find_sym_ver(start->syms_next, s, 0, 0, &req);
			if (!def.sym && caller && (!caller->in_syms || caller->runtime_loaded) && caller->deps) {
				for (size_t i = 0; caller->deps[i]; i++) {
					if (caller->deps[i] == caller) continue;
					def = find_sym_single(caller->deps[i], s, 0, &req);
					if (def.sym) break;
				}
			}
		}
		if (!def.sym && nsid > 0)
			def = find_sym_single(&ldso, s, 0, &req);
	} else if (__dl_invalid_handle(p)) {
		return 0;
	} else {
		def = find_sym_ver(p, s, 0, 1, &req);
	}
	if (!def.sym) {
		if (has_ver)
			error("undefined symbol: %s, version %s", s, v);
		else
			error("Symbol not found: %s", s);
		return 0;
	}
	if ((def.sym->st_info&0xf) == STT_TLS) {
		if (runtime && ra && (p == RTLD_DEFAULT || p == RTLD_NEXT) && def.dso && def.dso->runtime_loaded)
			add_sym_dep(caller, def.dso);
		return __tls_get_addr((tls_mod_off_t []){def.dso->tls_id, def.sym->st_value-DTP_OFFSET});
	}
	if (runtime && ra && (p == RTLD_DEFAULT || p == RTLD_NEXT) && def.dso && def.dso->runtime_loaded)
		add_sym_dep(caller, def.dso);
	if (out_def) *out_def = def;
	if (out_caller) *out_caller = caller;
	if (DL_FDPIC && (def.sym->st_info&0xf) == STT_FUNC)
		return def.dso->funcdescs + (def.sym - def.dso->syms);
	if (def.sym->st_shndx != SHN_UNDEF
	    && (def.sym->st_info&0xf) == STT_GNU_IFUNC && !ldd_mode)
		*is_ifunc = 1;
	void *resolved = laddr(def.dso, def.sym->st_value);
	if (ld_debug_mask & D_BINDINGS)
		ld_dbg(D_BINDINGS, "dlsym bound `%s' to %s (%p)", s, def.dso->name, resolved);
	return resolved;
}

static const char *ldso_dladdr_fname(void)
{
	static char buf[PATH_MAX];
	static volatile int state;
	static const char *cached;

	if (state == 2) {
		a_barrier();
		return cached;
	}
	while (a_cas(&state, 0, 1) != 0) {
		if (state == 2) {
			a_barrier();
			return cached;
		}
		a_spin();
	}

	const char *name = ldso.name;
	const char *slash = name ? strrchr(name, '/') : 0;
	const char *base = slash ? slash + 1 : name;
	if (base && !strncmp(base, "libc.so", 7) && (!base[7] || base[7] == '.')) {
		cached = name;
	} else if (name && name[0] == '/') {
		char cur[PATH_MAX], link[PATH_MAX];
		size_t n = strnlen(name, sizeof cur);
		if (n < sizeof cur) {
			memcpy(cur, name, n + 1);
			for (int hop = 0; hop < 8; hop++) {
				ssize_t r = __syscall(SYS_readlinkat, AT_FDCWD, cur, link, sizeof link - 1);
				if (r <= 0) break;
				link[r] = 0;
				if (link[0] == '/') {
					memcpy(cur, link, (size_t)r + 1);
				} else {
					char *s = strrchr(cur, '/');
					size_t dirlen = s ? (size_t)(s - cur + 1) : 0;
					if (dirlen + (size_t)r >= sizeof cur) break;
					memcpy(cur + dirlen, link, (size_t)r + 1);
				}
				const char *cs = strrchr(cur, '/');
				const char *cb = cs ? cs + 1 : cur;
				if (!strncmp(cb, "libc.so", 7) && (!cb[7] || cb[7] == '.')) {
					memcpy(buf, cur, strlen(cur) + 1);
					cached = buf;
					break;
				}
			}
		}
		if (!cached) cached = ldso.shortname ? ldso.shortname : name;
	} else {
		cached = ldso.shortname ? ldso.shortname : name;
	}
	a_store(&state, 2);
	return cached;
}

static int do_dladdr(const void *addr_arg, Dl_info *info, void **extra_info, int flags)
{
	size_t addr = (size_t)addr_arg;
	struct dso *p;
	Sym *sym, *bestsym = 0;
	uint32_t nsym;
	char *strings;
	size_t best = 0;

	if (!addr_arg) return 0;

	int locked = dynlink_rdlock();
	p = addr2dso(addr);
	if (!p) {
		dynlink_unlock(locked);
		return 0;
	}

	sym = p->syms;
	strings = p->strings;
	nsym = (p->syms && (p->hashtab || p->ghashtab)) ? count_syms(p) : 0;

	if (DL_FDPIC) {
		size_t idx = (addr-(size_t)p->funcdescs)
			/ sizeof(*p->funcdescs);
		if (idx < nsym && (sym[idx].st_info&0xf) == STT_FUNC) {
			best = (size_t)(p->funcdescs + idx);
			bestsym = sym + idx;
		}
	}

	if (!best) for (; nsym; nsym--, sym++) {
		unsigned type = sym->st_info & 0xf;
		unsigned bind = sym->st_info >> 4;
		unsigned vis = sym->st_other & 3;
		if (!sym->st_value
		 || sym->st_shndx == SHN_ABS
		 || type == STT_TLS
		 || !(1<<type & OK_TYPES)
		 || !(1<<bind & OK_BINDS)
		 || vis == STV_HIDDEN
		 || vis == STV_INTERNAL)
			continue;
		size_t symaddr = (size_t)laddr(p, sym->st_value);
		if (symaddr > addr || symaddr <= best)
			continue;
		if (sym->st_size == 0 || sym->st_shndx == SHN_UNDEF) {
			if (addr != symaddr)
				continue;
		} else {
			if (addr - symaddr >= sym->st_size)
				continue;
		}
		best = symaddr;
		bestsym = sym;
		if (addr == symaddr)
			break;
	}

	info->dli_fname = (p == &ldso) ? ldso_dladdr_fname() : p->name;
	info->dli_fbase = p->map;

	if (!best) {
		info->dli_sname = 0;
		info->dli_saddr = 0;
		bestsym = 0;
	} else {
		if (DL_FDPIC && (bestsym->st_info&0xf) == STT_FUNC)
			best = (size_t)(p->funcdescs + (bestsym - p->syms));
		info->dli_sname = strings + bestsym->st_name;
		info->dli_saddr = (void *)best;
	}

	if (flags == RTLD_DL_SYMENT) {
		*(const Sym **)extra_info = bestsym;
	} else if (flags == RTLD_DL_LINKMAP) {
		*(struct link_map **)extra_info = (struct link_map *)p;
	}

	dynlink_unlock(locked);
	return 1;
}

int dladdr(const void *addr_arg, Dl_info *info)
{
	return do_dladdr(addr_arg, info, 0, 0);
}

int dladdr1(const void *addr_arg, Dl_info *info, void **extra_info, int flags)
{
	return do_dladdr(addr_arg, info, extra_info, flags);
}

int _dl_find_object(void *addr, struct dl_find_object *result)
{
	struct dso *p;
	int locked, ret = -1;

	if (!addr || !result)
		return -1;

	locked = dynlink_rdlock();
	for (int n = 0; n < TOTAL_NS_MAX && ret < 0; n++) {
		for (p = dso_ns[n].head; p; p = p->next) {
			if (DL_FDPIC && p->loadmap) {
				size_t i;
				uintptr_t min_start = UINTPTR_MAX, max_end = 0;
				int hit = 0;
				for (i = 0; i < p->loadmap->nsegs; i++) {
					uintptr_t s = p->loadmap->segs[i].addr;
					uintptr_t m = p->loadmap->segs[i].p_memsz;
					if (!m) continue;
					if (s < min_start) min_start = s;
					if (s + m > max_end) max_end = s + m;
					if ((uintptr_t)addr - s < m) hit = 1;
				}
				if (hit) {
					*result = (struct dl_find_object){0};
					result->dlfo_map_start = (void *)min_start;
					result->dlfo_map_end = (void *)max_end;
					result->dlfo_link_map = (struct link_map *)p;
					ret = 0;
					break;
				}
			} else if (p->phdr && p->phnum > 0) {
				size_t entsz = p->phentsize ? p->phentsize : sizeof(Phdr);
				if (__dl_match_phdrs((uintptr_t)addr, (uintptr_t)p->base,
				    p->phdr, (size_t)p->phnum, entsz,
				    (struct link_map *)p, result) == 0) {
					ret = 0;
					break;
				}
			}
		}
	}
	dynlink_unlock(locked);
	return ret;
}

static const char *get_dso_origin(struct dso *p)
{
	char tmp[PATH_MAX];
	const char *path = 0;
	if (p->origin) return p->origin;
	if (p == app_dso) {
		ssize_t n = readlink("/proc/self/exe", tmp, sizeof tmp - 1);
		if (n > 0) {
			tmp[n] = 0;
			path = tmp;
		}
	}
	if (!path) path = p->name;
	if (!path || !*path) return 0;

	const char *slash = strrchr(path, '/');
	size_t len;
	if (!slash) {
		path = ".";
		len = 1;
	} else if (slash == path) {
		len = 1;
	} else {
		len = slash - path;
	}
	char *copy = malloc(len + 1);
	if (!copy) return 0;
	memcpy(copy, path, len);
	copy[len] = 0;
	p->origin = copy;
	return p->origin;
}

static int collect_serinfo(struct dso *p, Dl_serinfo *si, int populate)
{
	char rbuf[PATH_MAX];
	if (p->rpath_orig && !p->rpath)
		fixup_rpath(p, rbuf, sizeof rbuf);
	ensure_sys_path();

	const char *rp = p->rpath ? p->rpath : p->rpath_orig;
	const char *lists[3];
	if (p->has_runpath) {
		lists[0] = env_path;
		lists[1] = rp;
		lists[2] = sys_path;
	} else {
		lists[0] = rp;
		lists[1] = env_path;
		lists[2] = sys_path;
	}

	unsigned int cnt = 0;
	size_t str_bytes = 0;
	for (int k = 0; k < 3; k++) {
		const char *s = lists[k];
		if (!s) continue;
		for (;;) {
			s += strspn(s, ":\n");
			size_t l = strcspn(s, ":\n");
			if (!l) break;
			cnt++;
			str_bytes += l + 1;
			s += l;
		}
	}

	size_t hdr_bytes = offsetof(Dl_serinfo, dls_serpath)
		+ (cnt ? (size_t)cnt : 1) * sizeof(Dl_serpath);
	size_t needed = hdr_bytes + str_bytes;

	if (!populate) {
		si->dls_cnt = cnt;
		si->dls_size = needed;
		return 0;
	}
	if (si->dls_size < needed) {
		error("Buffer too small for RTLD_DI_SERINFO");
		return -1;
	}

	char *dst = (char *)si + hdr_bytes;
	unsigned int idx = 0;
	for (int k = 0; k < 3; k++) {
		const char *s = lists[k];
		if (!s) continue;
		for (;;) {
			s += strspn(s, ":\n");
			size_t l = strcspn(s, ":\n");
			if (!l) break;
			memcpy(dst, s, l);
			dst[l] = 0;
			si->dls_serpath[idx].dls_name = dst;
			si->dls_serpath[idx].dls_flags = 0;
			idx++;
			dst += l + 1;
			s += l;
		}
	}
	si->dls_cnt = cnt;
	return 0;
}

hidden int __dlinfo(void *h, int req, void *res)
{
	int rc = -1;
	int need_wrlock = (req == RTLD_DI_SERINFO || req == RTLD_DI_SERINFOSIZE
		|| req == RTLD_DI_ORIGIN || req == RTLD_DI_ORIGIN_PATH);
	int self_owns = (audit_wrlock_owner && audit_wrlock_owner == __pthread_self());

	if (!self_owns) {
		if (need_wrlock) pthread_rwlock_wrlock(&lock);
		else pthread_rwlock_rdlock(&lock);
	}

	if (__dl_invalid_handle(h)) goto out;
	if (!res) {
		error("Invalid NULL argument to dlinfo");
		goto out;
	}

	struct dso *p = h;
	switch (req) {
	case RTLD_DI_LMID:
		*(Lmid_t *)res = p->nsid;
		rc = 0;
		break;
	case RTLD_DI_LINKMAP:
		*(struct link_map **)res = (struct link_map *)p;
		rc = 0;
		break;
	case RTLD_DI_SERINFOSIZE:
		rc = collect_serinfo(p, res, 0);
		break;
	case RTLD_DI_SERINFO:
		rc = collect_serinfo(p, res, 1);
		break;
	case RTLD_DI_ORIGIN: {
		const char *orig = get_dso_origin(p);
		if (!orig) {
			error("Cannot determine origin for %s", p->name ? p->name : "(null)");
			break;
		}
		strcpy((char *)res, orig);
		rc = 0;
		break;
	}
	case RTLD_DI_ORIGIN_PATH:
		*(const char **)res = get_dso_origin(p);
		rc = 0;
		break;
	case RTLD_DI_TLS_MODID:
		*(size_t *)res = p->tls.size ? p->tls_id : 0;
		rc = 0;
		break;
	case RTLD_DI_TLS_DATA: {
		size_t modid = p->tls.size ? p->tls_id : 0;
		pthread_t self = __pthread_self();
		if (modid > 0 && self->dtv && modid <= (size_t)self->dtv[0]
		    && self->dtv[modid])
			*(void **)res = (void *)(self->dtv[modid] - DTP_OFFSET);
		else
			*(void **)res = 0;
		rc = 0;
		break;
	}
	case RTLD_DI_PHDR:
		*(const Phdr **)res = p->phdr;
		rc = (int)p->phnum;
		break;
	default:
		error("Unsupported dlinfo request %d", req);
		break;
	}

	if (rc >= 0) __pthread_self()->dlerror_flag = 0;
out:
	if (!self_owns) pthread_rwlock_unlock(&lock);
	return rc;
}

static void *dlsym_common(void *restrict p, const char *restrict s, const char *restrict v, int has_ver, void *restrict ra)
{
	void *res;
	int is_ifunc;
	struct symdef def = {0};
	struct dso *caller = 0;
	int locked = dynlink_rdlock();
	res = do_dlsym(p, s, v, has_ver, ra, &is_ifunc, &def, &caller);
	dynlink_unlock(locked);
	if (is_ifunc) {
		if (!res) {
			error("Error resolving IFUNC symbol %s: null resolver address", s);
			return 0;
		}
		res = __call_ifunc_resolver((uintptr_t)res);
		if (!res) {
			error("Error resolving IFUNC symbol %s: resolver returned NULL", s);
			return 0;
		}
	}
	if (res && def.sym && def.dso && nauditors > 0)
		res = (void *)audit_symbind(caller, def.dso, def.sym, (size_t)res, s, LA_SYMB_DLSYM);
	return res;
}

hidden void *__dlsym(void *restrict p, const char *restrict s, void *restrict ra)
{
	return dlsym_common(p, s, 0, 0, ra);
}

hidden void *__dlvsym(void *restrict p, const char *restrict s, const char *restrict v, void *restrict ra)
{
	return dlsym_common(p, s, v, 1, ra);
}

#if _REDIR_TIME64
static const char *redir_time64_name(const char *s, char *redir, size_t redir_sz)
{
	const char *suffix, *suffix2 = "";

	if (!s) return s;
	size_t l = strnlen(s, redir_sz);
	if (l<4 || l==redir_sz) return s;
	if (s[l-2]=='_' && s[l-1]=='r') {
		l -= 2;
		suffix2 = s+l;
	}
	if (l<4) return s;
	if (!strcmp(s+l-4, "time")) suffix = "64";
	else suffix = "_time64";

	snprintf(redir, redir_sz, "__%.*s%s%s", (int)l, s, suffix, suffix2);
	if (find_sym_single(&ldso, redir, 1, 0).sym) return redir;
	return s;
}
#endif

hidden void *__dlsym_redir_time64(void *restrict p, const char *restrict s, void *restrict ra)
{
#if _REDIR_TIME64
	char redir[36];
	s = redir_time64_name(s, redir, sizeof redir);
#endif
	return __dlsym(p, s, ra);
}

hidden void *__dlvsym_redir_time64(void *restrict p, const char *restrict s, const char *restrict v, void *restrict ra)
{
#if _REDIR_TIME64
	char redir[36];
	s = redir_time64_name(s, redir, sizeof redir);
#endif
	return __dlvsym(p, s, v, ra);
}

int dl_iterate_phdr(int(*callback)(struct dl_phdr_info *info, size_t size, void *data), void *data)
{
	struct dso *current;
	struct dl_phdr_info info;
	int ret = 0;
	int ns = 0;
	for(current = dso_ns[0].head; current;) {
		info.dlpi_addr      = (uintptr_t)current->base;
		info.dlpi_name      = current->name;
		info.dlpi_phdr      = current->phdr;
		info.dlpi_phnum     = current->phnum;
		info.dlpi_adds      = gencnt;
		info.dlpi_subs      = gencnt_subs;
		info.dlpi_tls_modid = current->tls_id;
		info.dlpi_tls_data = !current->tls_id ? 0 :
			__tls_get_addr((tls_mod_off_t[]){current->tls_id,0});

		ret = (callback)(&info, sizeof (info), data);

		if (ret != 0) break;

		int locked = dynlink_rdlock();
		current = current->next;
		while (!current && ++ns < DL_NS_MAX) {
			if (dso_ns[ns].active && !dso_ns[ns].reserved)
				current = dso_ns[ns].head;
		}
		dynlink_unlock(locked);
	}
	return ret;
}

static void error_impl(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	if (!runtime) {
		vdprintf(2, fmt, ap);
		dprintf(2, "\n");
		ldso_fail = 1;
		va_end(ap);
		return;
	}
	__dl_vseterr(fmt, ap);
	va_end(ap);
}

static void error_noop(const char *fmt, ...)
{
}

static void set_errno_impl(int e)
{
	errno = e;
}

static void set_errno_noop(int e)
{
}
