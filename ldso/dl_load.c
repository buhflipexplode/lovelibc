#include "dynlink_impl.h"

hidden char *__dl_env_path;
hidden char *__dl_sys_path;
static int __dl_sys_path_custom;
hidden int __dl_ldso_referenced;

#if defined(__x86_64__) && !defined(__ILP32__)
static const char __dl_default_sys_path[] =
	"/lib:/usr/local/lib:/usr/lib:/lib/x86_64-linux-gnu:/usr/lib/x86_64-linux-gnu";
#elif defined(__aarch64__)
static const char __dl_default_sys_path[] =
	"/lib:/usr/local/lib:/usr/lib:/lib/aarch64-linux-gnu:/usr/lib/aarch64-linux-gnu";
#elif defined(__i386__)
static const char __dl_default_sys_path[] =
	"/lib:/usr/local/lib:/usr/lib:/lib/i386-linux-gnu:/usr/lib/i386-linux-gnu";
#elif defined(__riscv) && __riscv_xlen == 64
static const char __dl_default_sys_path[] =
	"/lib:/usr/local/lib:/usr/lib:/lib/riscv64-linux-gnu:/usr/lib/riscv64-linux-gnu";
#else
static const char __dl_default_sys_path[] = "/lib:/usr/local/lib:/usr/lib";
#endif

/* Donate unused page-alignment padding around writable PT_LOAD segments (outside
 * PT_GNU_RELRO) to the heap allocator for startup-mapped objects that will
 * never be unmapped. */
static void reclaim(struct dso *dso, size_t start, size_t end)
{
	if (start >= dso->relro_start && start < dso->relro_end) start = dso->relro_end;
	if (end   >= dso->relro_start && end   < dso->relro_end) end = dso->relro_start;
	if (start >= end) return;
	char *base = laddr_pg(dso, start);
	__malloc_donate(base, base + (end - start));
}

hidden void __dl_reclaim_gaps(struct dso *dso)
{
	Phdr *ph = dso->phdr;
	size_t phcnt = dso->phnum;

	for (; phcnt--; ph = (void *)((char *)ph + dso->phentsize)) {
		if (ph->p_type != PT_LOAD) continue;
		if ((ph->p_flags & (PF_R | PF_W)) != (PF_R | PF_W)) continue;
		if (ph->p_memsz == 0) continue;
		reclaim(dso, ph->p_vaddr & -PAGE_SIZE, ph->p_vaddr);
		reclaim(dso, ph->p_vaddr + ph->p_memsz,
			(ph->p_vaddr + ph->p_memsz + PAGE_SIZE - 1) & -PAGE_SIZE);
	}
}

static ssize_t read_loop(int fd, void *p, size_t n)
{
	for (size_t i = 0; i < n;) {
		ssize_t l = read(fd, (char *)p + i, n - i);
		if (l < 0) {
			if (errno == EINTR) continue;
			return -1;
		}
		if (l == 0) return i;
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
		q = mmap(p, n, prot, flags | MAP_FIXED, fd, off);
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
	for (q = p; n; q += r, off += r, n -= r) {
		r = read(fd, q, n);
		if (r < 0 && errno != EINTR) return MAP_FAILED;
		if (!r) {
			memset(q, 0, n);
			break;
		}
	}
	return p;
}

static void __dl_unmap_library(struct dso *dso)
{
	if (dso->loadmap) {
		for (size_t i = 0; i < dso->loadmap->nsegs; i++) {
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

hidden void __dl_free_dso(struct dso *p)
{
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
	__dl_unmap_library(p);
	free(p);
}

static unsigned phdr_prot(uint32_t p_flags)
{
	return ((p_flags & PF_R) ? PROT_READ  : 0) |
	       ((p_flags & PF_W) ? PROT_WRITE : 0) |
	       ((p_flags & PF_X) ? PROT_EXEC  : 0);
}

hidden void *__dl_map_library(int fd, struct dso *dso)
{
	Ehdr buf[(896 + sizeof(Ehdr)) / sizeof(Ehdr)];
	void *allocated_buf = 0;
	size_t phsize;
	size_t addr_min = SIZE_MAX, addr_max = 0, map_len;
	size_t this_min, this_max;
	size_t nsegs = 0;
	off_t off_start = 0;
	Ehdr *eh;
	Phdr *ph, *ph0;
	unsigned prot = 0;
	unsigned char *map = MAP_FAILED, *base;
	size_t dyn = 0;
	size_t tls_image = 0;
	size_t i;
	struct stat st;

	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode))
		goto noexec;
	ssize_t l = read(fd, buf, sizeof buf);
	eh = buf;
	if (l < 0) return 0;
	if ((size_t)l < sizeof *eh || !dl_ehdr_arch_ok(eh)
	    || eh->e_phentsize < sizeof(Phdr) || !eh->e_phnum)
		goto noexec;

	phsize = eh->e_phentsize * eh->e_phnum;
	if (phsize > sizeof buf - sizeof *eh) {
		allocated_buf = malloc(phsize);
		if (!allocated_buf) return 0;
		l = pread(fd, allocated_buf, phsize, eh->e_phoff);
		if (l < 0) goto error;
		if ((size_t)l != phsize) goto noexec;
		ph = ph0 = allocated_buf;
	} else if (eh->e_phoff + phsize > (size_t)l) {
		l = pread(fd, buf + 1, phsize, eh->e_phoff);
		if (l < 0) goto error;
		if ((size_t)l != phsize) goto noexec;
		ph = ph0 = (void *)(buf + 1);
	} else {
		ph = ph0 = (void *)((char *)buf + eh->e_phoff);
	}

	for (i = eh->e_phnum; i; i--, ph = (void *)((char *)ph + eh->e_phentsize)) {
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
			if (!__dl_runtime && ph->p_memsz > __default_stacksize) {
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
			prot = phdr_prot(ph->p_flags);
		}
		if (ph->p_vaddr + ph->p_memsz > addr_max)
			addr_max = ph->p_vaddr + ph->p_memsz;
	}
	if (!dyn) goto noexec;

	if (DL_FDPIC && !(eh->e_flags & FDPIC_CONSTDISP_FLAG)) {
		dso->loadmap = calloc(1, sizeof *dso->loadmap
			+ nsegs * sizeof *dso->loadmap->segs);
		if (!dso->loadmap) goto error;
		dso->loadmap->nsegs = nsegs;
		for (ph = ph0, i = 0; i < nsegs; ph = (void *)((char *)ph + eh->e_phentsize)) {
			if (ph->p_type != PT_LOAD) continue;
			prot = phdr_prot(ph->p_flags);
			map = mmap(0, ph->p_memsz + (ph->p_vaddr & (PAGE_SIZE - 1)),
				prot, MAP_PRIVATE,
				fd, ph->p_offset & -PAGE_SIZE);
			if (map == MAP_FAILED) {
				__dl_unmap_library(dso);
				goto error;
			}
			dso->loadmap->segs[i].addr = (size_t)map +
				(ph->p_vaddr & (PAGE_SIZE - 1));
			dso->loadmap->segs[i].p_vaddr = ph->p_vaddr;
			dso->loadmap->segs[i].p_memsz = ph->p_memsz;
			i++;
			if (prot & PROT_WRITE) {
				size_t brk = (ph->p_vaddr & (PAGE_SIZE - 1)) + ph->p_filesz;
				size_t pgbrk = (brk + PAGE_SIZE - 1) & -PAGE_SIZE;
				size_t pgend = (brk + ph->p_memsz - ph->p_filesz
					+ PAGE_SIZE - 1) & -PAGE_SIZE;
				if (pgend > pgbrk && mmap_fixed(map + pgbrk,
					pgend - pgbrk, prot,
					MAP_PRIVATE | MAP_FIXED | MAP_ANONYMOUS,
					-1, off_start) == MAP_FAILED)
					goto error;
				memset(map + brk, 0, pgbrk - brk);
			}
		}
		map = (void *)dso->loadmap->segs[0].addr;
		map_len = 0;
		goto done_mapping;
	}

	addr_max = (addr_max + PAGE_SIZE - 1) & -PAGE_SIZE;
	addr_min &= -PAGE_SIZE;
	off_start &= -PAGE_SIZE;
	map_len = addr_max - addr_min + off_start;
	/* Reserve contiguous virtual address space spanning all PT_LOAD segments,
	 * then MAP_FIXED individual segments with their exact protections over it. */
	map = DL_NOMMU_SUPPORT
		? mmap((void *)addr_min, map_len, PROT_READ | PROT_WRITE | PROT_EXEC,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)
		: mmap((void *)addr_min, map_len, prot,
			MAP_PRIVATE, fd, off_start);
	if (map == MAP_FAILED) goto error;
	dso->map = map;
	dso->map_len = map_len;
	if (eh->e_type != ET_DYN && addr_min && map != (void *)addr_min) {
		errno = EBUSY;
		goto error;
	}
	base = map - addr_min;
	dso->phdr = 0;
	dso->phnum = 0;
	for (ph = ph0, i = eh->e_phnum; i; i--, ph = (void *)((char *)ph + eh->e_phentsize)) {
		if (ph->p_type != PT_LOAD) continue;
		if (!dso->phdr && eh->e_phoff >= ph->p_offset
		    && eh->e_phoff + phsize <= ph->p_offset + ph->p_filesz) {
			dso->phdr = (void *)(base + ph->p_vaddr
				+ (eh->e_phoff - ph->p_offset));
			dso->phnum = eh->e_phnum;
			dso->phentsize = eh->e_phentsize;
		}
		this_min = ph->p_vaddr & -PAGE_SIZE;
		this_max = (ph->p_vaddr + ph->p_memsz + PAGE_SIZE - 1) & -PAGE_SIZE;
		off_start = ph->p_offset & -PAGE_SIZE;
		prot = phdr_prot(ph->p_flags);
		if ((ph->p_vaddr & -PAGE_SIZE) != addr_min || DL_NOMMU_SUPPORT) {
			if (mmap_fixed(base + this_min, this_max - this_min, prot,
			    MAP_PRIVATE | MAP_FIXED, fd, off_start) == MAP_FAILED)
				goto error;
		}
		if (ph->p_memsz > ph->p_filesz && (ph->p_flags & PF_W)) {
			size_t brk = (size_t)base + ph->p_vaddr + ph->p_filesz;
			size_t pgbrk = (brk + PAGE_SIZE - 1) & -PAGE_SIZE;
			memset((void *)brk, 0, (pgbrk - brk) & (PAGE_SIZE - 1));
			if (pgbrk - (size_t)base < this_max &&
			    mmap_fixed((void *)pgbrk, (size_t)base + this_max - pgbrk, prot,
			    MAP_PRIVATE | MAP_FIXED | MAP_ANONYMOUS, -1, 0) == MAP_FAILED)
				goto error;
		}
	}
	for (i = 0; ((size_t *)(base + dyn))[i]; i += 2) {
		if (((size_t *)(base + dyn))[i] == DT_TEXTREL) {
			if (mprotect(map, map_len, PROT_READ | PROT_WRITE | PROT_EXEC)
			    && errno != ENOSYS)
				goto error;
			break;
		}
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
	if (map != MAP_FAILED) __dl_unmap_library(dso);
	free(allocated_buf);
	return 0;
}

/* Check whether an open file descriptor is a regular ELF image matching the
 * running architecture. Used during colon-separated path searches so mixed
 * 32-bit/64-bit multiarch directories skip foreign-ABI objects cleanly. */
static int elf_fd_matches_arch(int fd)
{
	struct stat st;
	Ehdr eh;

	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode))
		return 0;
	if (pread(fd, &eh, sizeof eh, 0) != (ssize_t)sizeof eh)
		return 0;
	return dl_ehdr_arch_ok(&eh);
}

/* Detect valid static ELF executables (PT_LOAD present, no PT_DYNAMIC) for
 * ldd trace mode so `ldd static_bin` reports "statically linked". */
hidden int __dl_is_static_elf(int fd)
{
	struct stat fst;
	Ehdr seh;

	if (fstat(fd, &fst) != 0 || !S_ISREG(fst.st_mode))
		return 0;
	if (pread(fd, &seh, sizeof seh, 0) != (ssize_t)sizeof seh)
		return 0;
	if (!dl_ehdr_arch_ok(&seh) || seh.e_phentsize < sizeof(Phdr)
	    || seh.e_phnum == 0 || seh.e_phnum > SIZE_MAX / seh.e_phentsize)
		return 0;

	size_t psz = (size_t)seh.e_phentsize * seh.e_phnum;
	if (seh.e_phoff > (uint64_t)fst.st_size
	    || psz > (uint64_t)fst.st_size - seh.e_phoff)
		return 0;

	Phdr *sph0 = malloc(psz);
	if (!sph0) return 0;

	int is_stat = 0;
	if (pread(fd, sph0, psz, seh.e_phoff) == (ssize_t)psz) {
		size_t nload = 0;
		int has_dyn = 0;
		for (size_t k = 0; k < seh.e_phnum; k++) {
			Phdr *sph = (void *)((char *)sph0 + k * seh.e_phentsize);
			if (sph->p_type == PT_LOAD) nload++;
			else if (sph->p_type == PT_DYNAMIC) has_dyn = 1;
		}
		if (nload > 0 && !has_dyn) is_stat = 1;
	}
	free(sph0);
	return is_stat;
}

static int path_open(const char *name, const char *s, char *buf, size_t buf_size)
{
	size_t l;
	int fd;
	for (;;) {
		s += strspn(s, ":\n");
		l = strcspn(s, ":\n");
		if (l - 1 >= INT_MAX) return -1;
		if ((size_t)snprintf(buf, buf_size, "%.*s/%s", (int)l, s, name) < buf_size) {
			if ((fd = open(buf, O_RDONLY | O_CLOEXEC)) >= 0) {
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
				/* Any negative value other than -1 inhibits further path search. */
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
		/* Main-program $ORIGIN cannot be trusted under AT_SECURE because
		 * the execve caller controls the pathname; trusted shared libraries
		 * loaded from system paths remain eligible below. */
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
		l = (size_t)(t - origin);
	} else {
		origin = ".";
		l = 1;
	}
	if (libc.secure && *origin != '/')
		return 0;
	*out_orig = origin;
	*out_len = l;
	return 1;
}

static int expand_origin_str(struct dso *p, const char *src, char **heap_out,
                             char *stack_out, size_t stack_sz, char *tmp_buf, size_t tmp_sz)
{
	size_t n = 0, l = 0, need;
	const char *s = src, *t, *origin;
	char *d;

	while ((t = strchr(s, '$'))) {
		if (strncmp(t, "$ORIGIN", 7) && strncmp(t, "${ORIGIN}", 9))
			return 0;
		s = t + 1;
		n++;
	}
	if (!n || n > SSIZE_MAX / PATH_MAX)
		return 0;
	int ok = resolve_dso_origin(p, &origin, &l, tmp_buf, tmp_sz);
	if (ok <= 0)
		return ok;
	need = strlen(src) + n * l + 1;
	if (heap_out) {
		d = malloc(need);
		if (!d) return -1;
		*heap_out = d;
	} else {
		if (need > stack_sz) return 0;
		d = stack_out;
	}
	s = src;
	while ((t = strchr(s, '$'))) {
		memcpy(d, s, (size_t)(t - s));
		d += t - s;
		memcpy(d, origin, l);
		d += l;
		s = t + 7 + 2 * (t[1] == '{');
	}
	strcpy(d, s);
	return 1;
}

hidden int __dl_fixup_rpath(struct dso *p, char *buf, size_t buf_size)
{
	if (p->rpath || !p->rpath_orig) return 0;
	if (!strchr(p->rpath_orig, '$')) {
		p->rpath = p->rpath_orig;
		return 0;
	}
	return expand_origin_str(p, p->rpath_orig, &p->rpath, 0, 0, buf, buf_size) < 0 ? -1 : 0;
}

/* Self-library classification IDs returned by match_self_lib():
 *   - 0:       libc / liblovelibc.so
 *   - 1..6:    standard POSIX sub-libraries (pthread, rt, m, dl, util, xnet);
 *              explicit pathnames containing '/' are NOT intercepted so direct
 *              dlopen("/custom/path/libdl.so") can load external copies.
 *   - 7..10:   compat core SONAMEs (resolv, anl, mvec, crypt/crypt.so.1);
 *              intercepted even with '/'. libcrypt.so.2 (libxcrypt) is left
 *              unmatched so external libxcrypt libraries still load normally.
 *   - 11..14:  platform ld-linux* interpreter SONAMEs.
 *   - 15:      ld-musl-*.so.1 interpreter SONAMEs.
 *   - 16:      active ldso pathname / shortname or ld-lovelibc-*.so.1. */
enum {
	SELF_LIB_LIBC       = 0,
	SELF_LIB_SUB_FIRST  = 1,
	SELF_LIB_SLASH_OK   = 7,
	SELF_LIB_CRYPT      = 10,
	SELF_LIB_CORE_END   = 11,
	SELF_LIB_LDLINUX    = 11,
	SELF_LIB_LDMUSL     = 15,
	SELF_LIB_LDLOVELIBC = 16
};

static int match_self_lib(const char *name)
{
	static const char *const core_libs[] = {
		"c", "pthread", "rt", "m", "dl", "util", "xnet",
		"resolv", "anl", "mvec"
	};
	static const char *const ld_names[] = {
		"ld-linux-x86-64.so.2",
		"ld-linux-aarch64.so.1",
		"ld-linux.so.2",
		"ld-linux-armhf.so.3",
	};

	if (!name || !*name) return -1;
	if (!strcmp(name, __dl_ldso.name) ||
	    (__dl_ldso.shortname && !strcmp(name, __dl_ldso.shortname)))
		return SELF_LIB_LDLOVELIBC;

	const char *slash = strrchr(name, '/');
	const char *base = slash ? slash + 1 : name;

	if (base[0] == 'l' && base[1] == 'i' && base[2] == 'b') {
		for (size_t i = 0; i < countof(core_libs); i++) {
			if (slash && i < SELF_LIB_SLASH_OK) continue;
			size_t len = strlen(core_libs[i]);
			if (strncmp(base + 3, core_libs[i], len) == 0) {
				const char *tail = base + 3 + len;
				if (strcmp(tail, ".so") == 0 ||
				    (strncmp(tail, ".so.", 4) == 0 && tail[4]))
					return (int)i;
			}
		}
		if (strcmp(base + 3, "crypt.so") == 0 ||
		    strcmp(base + 3, "crypt.so.1") == 0)
			return SELF_LIB_CRYPT;
	}

	for (size_t i = 0; i < countof(ld_names); i++) {
		if (strcmp(base, ld_names[i]) == 0)
			return (int)(SELF_LIB_LDLINUX + i);
	}

	if (strcmp(base, "liblovelibc.so") == 0)
		return SELF_LIB_LIBC;

	if (strncmp(base, "ld-lovelibc-", 12) == 0) {
		size_t blen = strlen(base);
		if (blen >= 18 && strcmp(base + blen - 5, ".so.1") == 0)
			return SELF_LIB_LDLOVELIBC;
	}

	if (strncmp(base, "ld-musl-", 8) == 0) {
		size_t blen = strlen(base);
		if (blen >= 14 && strcmp(base + blen - 5, ".so.1") == 0)
			return SELF_LIB_LDMUSL;
	}

	return -1;
}

hidden int __dl_is_reserved_lib(const char *name)
{
	return match_self_lib(name) >= 0;
}

/* Load the system library search path from <prefix>/etc/ld-lovelibc-<arch>.path
 * (or ld-musl-<arch>.path when invoked through an ld-musl-* symlink), keeping
 * lovelibc coexistence installs isolated from stock musl /etc/ld-musl-*.path. */
hidden void __dl_ensure_sys_path(void)
{
	struct stat st;
	if (__dl_sys_path) return;

	char *prefix = 0;
	size_t prefix_len = 0;
	if (__dl_ldso.name[0] == '/') {
		char *s, *t, *z;
		for (s = t = z = __dl_ldso.name; *s; s++)
			if (*s == '/') z = t, t = s;
		prefix_len = (size_t)(z - __dl_ldso.name);
		if (prefix_len < PATH_MAX)
			prefix = __dl_ldso.name;
	}
	if (!prefix) {
		prefix = "";
		prefix_len = 0;
	}

	const char *ldbase = strrchr(__dl_ldso.name, '/');
	ldbase = ldbase ? ldbase + 1 : __dl_ldso.name;
	int use_musl_path = strncmp(ldbase, "ld-musl-", 8) == 0;
	char etc_ldso_path[prefix_len + 1 + sizeof "/etc/ld-lovelibc-" LDSO_ARCH ".path"];
	snprintf(etc_ldso_path, sizeof etc_ldso_path,
		"%.*s/etc/%s-" LDSO_ARCH ".path",
		(int)prefix_len, prefix,
		use_musl_path ? "ld-musl" : "ld-lovelibc");

	int fd = open(etc_ldso_path, O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		size_t n = 0;
		if (!fstat(fd, &st)) n = (size_t)st.st_size;
		if ((__dl_sys_path = malloc(n + 1)))
			__dl_sys_path[n] = 0;
		if (!__dl_sys_path || read_loop(fd, __dl_sys_path, n) < 0) {
			free(__dl_sys_path);
			__dl_sys_path = "";
		} else {
			__dl_sys_path_custom = 1;
		}
		close(fd);
	} else if (errno != ENOENT) {
		__dl_sys_path = "";
	}
	if (!__dl_sys_path) __dl_sys_path = (char *)__dl_default_sys_path;
}

static int open_audit_explicit_path(const char *cand, char *buf, size_t buf_sz)
{
	int fd = open(cand, O_RDONLY | O_CLOEXEC);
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

static int audit_tier_path_open(struct dso *needed_by, Lmid_t nsid,
	const char *name, unsigned int ser_flag, const char *search_path,
	char *buf, size_t buf_sz)
{
	if (__dl_nauditors > 0 && nsid < DL_NS_MAX && !__pthread_self()->audit_depth) {
		char aud_buf[PATH_MAX];
		unsigned sec = libc.secure ? LA_SER_SECURE : 0;
		const char *cand = __dl_audit_objsearch(needed_by, name,
			ser_flag | sec, aud_buf, sizeof aud_buf);
		if (!cand) return -1;
		if (strchr(cand, '/'))
			return open_audit_explicit_path(cand, buf, buf_sz);
		return path_open(cand, search_path, buf, buf_sz);
	}
	return path_open(name, search_path, buf, buf_sz);
}

static int audit_tier_cache_open(struct dso *needed_by, Lmid_t nsid,
	const char *name, char *buf, size_t buf_sz)
{
	if (__dl_nauditors > 0 && nsid < DL_NS_MAX && !__pthread_self()->audit_depth) {
		char aud_buf[PATH_MAX];
		unsigned sec = libc.secure ? LA_SER_SECURE : 0;
		const char *cand = __dl_audit_objsearch(needed_by, name,
			LA_SER_CONFIG | sec, aud_buf, sizeof aud_buf);
		if (!cand) return -1;
		if (strchr(cand, '/'))
			return open_audit_explicit_path(cand, buf, buf_sz);
		return __dl_cache_open(cand, buf, buf_sz);
	}
	return __dl_cache_open(name, buf, buf_sz);
}

hidden void __dl_attach_ldso_to_base_ns(void)
{
	struct dso_ns *ns = &__dl_ns[LM_ID_BASE];
	if (!__dl_ldso.prev && ns->tail) {
		ns->tail->next = &__dl_ldso;
		__dl_ldso.prev = ns->tail;
		ns->tail = &__dl_ldso;
		__dl_audit_objopen_dso(&__dl_ldso);
	}
}

static struct dso *find_loaded_named_dso(struct dso_ns *ns, Lmid_t nsid, const char *name)
{
	for (struct dso *p = (nsid == 0 && ns->head) ? ns->head->next : ns->head; p; p = p->next) {
		if (!p->unloading && ((p->shortname && !strcmp(p->shortname, name))
		    || (p->soname && !strcmp(p->soname, name))))
			return p;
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
			if (__dl_fixup_rpath(p, buf, buf_size) < 0)
				return -2;
			if (p->rpath) {
				DL_DBG(D_LIBS, "find library=%s; searching rpath=%s (from %s)",
					name, p->rpath, p->name);
				fd = audit_tier_path_open(needed_by, nsid, name,
					LA_SER_RUNPATH, p->rpath, buf, buf_size);
			}
		}
		return fd;
	}
	if (!needed_by->has_runpath) return -1;
	if (__dl_fixup_rpath(needed_by, buf, buf_size) < 0)
		return -2;
	if (needed_by->rpath) {
		DL_DBG(D_LIBS, "find library=%s; searching runpath=%s (from %s)",
			name, needed_by->rpath, needed_by->name);
		fd = audit_tier_path_open(needed_by, nsid, name,
			LA_SER_RUNPATH, needed_by->rpath, buf, buf_size);
	}
	return fd;
}

static void advance_dynamic_tls_offset(struct dso *p)
{
	__dl_tls_align = MAXP2(__dl_tls_align, p->tls.align);
	if (__dl_runtime && __dl_tls_offset < __dl_static_tls_limit)
		__dl_tls_offset = __dl_static_tls_limit;
#ifdef TLS_ABOVE_TP
	p->tls.offset = __dl_tls_offset + ((p->tls.align - 1) &
		(-__dl_tls_offset + (uintptr_t)p->tls.image));
	__dl_tls_offset = p->tls.offset + p->tls.size;
#else
	__dl_tls_offset += p->tls.size + p->tls.align - 1;
	__dl_tls_offset -= (__dl_tls_offset + (uintptr_t)p->tls.image) & (p->tls.align - 1);
	p->tls.offset = __dl_tls_offset;
#endif
}

/* Assign static or dynamic TLS offset and module ID to a newly loaded DSO.
 * At runtime, DF_STATIC_TLS modules consume from the pre-reserved static TLS
 * surplus when space and alignment permit; otherwise per-thread dynamic TLS
 * buffers are preallocated and a reclaimed or fresh DTV slot is assigned. */
static int setup_dso_tls(struct dso *p)
{
	size_t flags = 0;
	struct tls_slot *ts = 0;

	if (!__dl_runtime) {
		p->static_tls = 1;
	} else {
		search_vec(p->dynv, &flags, DT_FLAGS);
		if ((flags & DF_STATIC_TLS) && p->tls.align <= __dl_tls_align) {
			size_t rem = __dl_static_tls_limit - __dl_static_tls_offset;
#ifdef TLS_ABOVE_TP
			size_t adj = (p->tls.align - 1) &
				(-__dl_static_tls_offset + (uintptr_t)p->tls.image);
			if (p->tls.size <= rem && adj <= rem - p->tls.size) {
				p->tls.offset = __dl_static_tls_offset + adj;
				__dl_static_tls_offset = p->tls.offset + p->tls.size;
				p->static_tls = 1;
			}
#else
			if (p->tls.size <= rem
			    && p->tls.align - 1 <= SIZE_MAX - (__dl_static_tls_offset + p->tls.size)) {
				size_t end = __dl_static_tls_offset + p->tls.size + p->tls.align - 1;
				end -= (end + (uintptr_t)p->tls.image) & (p->tls.align - 1);
				if (end <= __dl_static_tls_limit) {
					p->tls.offset = end;
					__dl_static_tls_offset = end;
					p->static_tls = 1;
				}
			}
#endif
		}
	}

	if (__dl_runtime && !p->static_tls) {
		size_t n_th = (size_t)libc.threads_minus_1 + 1;
		size_t per_th = p->tls.size + p->tls.align;
		if (per_th && n_th > SIZE_MAX / per_th)
			return -1;
		if (per_th) {
			p->tls_runtime_buf = calloc(n_th, per_th);
			if (!p->tls_runtime_buf)
				return -1;
		}
		for (struct tls_slot *s = __dl_tls_slots_head; s; s = s->next) {
			if (!s->in_use && s != &__dl_app_tls_slot) {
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
			advance_dynamic_tls_offset(p);
			ts->mod.offset = p->tls.offset;
			ts->alloc_size = p->tls.size;
			ts->alloc_align = p->tls.align;
		}
	} else {
		ts = calloc(1, sizeof *ts);
		if (!ts) {
			free(p->tls_runtime_buf);
			p->tls_runtime_buf = 0;
			return -1;
		}
		p->tls_id = ++__dl_tls_cnt;
		if (!p->static_tls || !__dl_runtime)
			advance_dynamic_tls_offset(p);
		ts->mod = p->tls;
		ts->mod.next = 0;
		ts->id = p->tls_id;
		ts->alloc_size = p->tls.size;
		ts->alloc_align = p->tls.align;
		ts->in_use = 1;
		ts->owner = p;
		if (__dl_tls_slots_tail) __dl_tls_slots_tail->next = ts;
		else __dl_tls_slots_head = ts;
		__dl_tls_slots_tail = ts;
		if (__dl_tls_tail) __dl_tls_tail->next = &ts->mod;
		else libc.tls_head = &ts->mod;
		__dl_tls_tail = &ts->mod;
	}

	DL_DBG(D_TLS, "TLS module %s: modid=%zu static=%d size=%zu align=%zu offset=%zu static_used=%zu/%zu",
		p->name, p->tls_id, (int)p->static_tls, p->tls.size,
		p->tls.align, p->tls.offset, __dl_static_tls_offset, __dl_static_tls_limit);
	return 0;
}

hidden struct dso *__dl_load_library(const char *name, struct dso *needed_by, Lmid_t nsid)
{
	struct dso_ns *ns = &__dl_ns[nsid];
	char buf[PATH_MAX];
	const char *pathname;
	unsigned char *map;
	struct dso *p, temp_dso = { 0 };
	int fd = -1;
	struct stat st;

	if (!*name) {
		errno = EINVAL;
		return 0;
	}

	/* Intercept references to libc / loader SONAMEs so the active libc.so
	 * satisfies them, except when a dependent explicitly ships a distinct
	 * unversioned non-libc core DSO (e.g. bundled libdl.so) in its RPATH/RUNPATH. */
	int self_id = match_self_lib(name);
	if (self_id >= 0) {
		size_t nlen = strlen(name);
		if (self_id >= SELF_LIB_SUB_FIRST && self_id < SELF_LIB_CORE_END
		    && !strchr(name, '/') && nlen > 3 && !strcmp(name + nlen - 3, ".so")) {
			p = find_loaded_named_dso(ns, nsid, name);
			if (p) return p;
			if (!__dl_noload && needed_by && nlen <= NAME_MAX) {
				int rfd = search_explicit_rpath(needed_by, nsid, name,
					buf, sizeof buf, needed_by->has_runpath);
				if (rfd >= 0) {
					unsigned char magic[SELFMAG];
					if (pread(rfd, magic, sizeof magic, 0) == sizeof magic
					    && !memcmp(magic, ELFMAG, SELFMAG)
					    && fstat(rfd, &st) == 0
					    && !(__dl_ldso.ino && st.st_dev == __dl_ldso.dev
					         && st.st_ino == __dl_ldso.ino)) {
						fd = rfd;
						pathname = buf;
						DL_DBG(D_LIBS, "found bundled core library=%s at %s", name, buf);
						goto have_fd;
					}
					close(rfd);
				}
			}
		}
		if (__dl_ldd_mode && self_id < SELF_LIB_LDLOVELIBC) {
			static unsigned char ldd_reported[SELF_LIB_LDLOVELIBC];
			if ((size_t)self_id < sizeof ldd_reported && !ldd_reported[self_id]) {
				ldd_reported[self_id] = 1;
				dprintf(1, "\t%s => %s (%p)\n",
					name, __dl_ldso.name, __dl_ldso.base);
			}
		}
		/* Attach ldso immediately on direct libc/ld-* references; defer
		 * attachment for sub-library aliases (libpthread, libdl, etc.)
		 * until direct dependencies finish loading so breadth-first symbol
		 * interposition order matches native link-map expectations. */
		if (nsid == 0 && !__dl_ldso.prev) {
			if (self_id == SELF_LIB_LIBC || self_id >= SELF_LIB_LDMUSL)
				__dl_attach_ldso_to_base_ns();
			else
				__dl_ldso_referenced = 1;
		}
		return &__dl_ldso;
	}

	char orig_aud_buf[PATH_MAX];
	if (__dl_nauditors > 0 && nsid < DL_NS_MAX && !__pthread_self()->audit_depth) {
		unsigned sec = libc.secure ? LA_SER_SECURE : 0;
		const char *cand = __dl_audit_objsearch(needed_by, name, LA_SER_ORIG | sec,
			orig_aud_buf, sizeof orig_aud_buf);
		if (!cand) return 0;
		name = cand;
	}

	if (strchr(name, '/')) {
		pathname = name;
		fd = open(name, O_RDONLY | O_CLOEXEC);
	} else {
		p = find_loaded_named_dso(ns, nsid, name);
		if (p) return p;
		if (strlen(name) > NAME_MAX) return 0;

		/* Library search order:
		 *   1. DT_RPATH chain (when DT_RUNPATH is absent)
		 *   2. LD_LIBRARY_PATH
		 *   3. DT_RUNPATH of immediate requester
		 *   4. Custom /etc/ld-{lovelibc,musl}-<arch>.path (when present)
		 *   5. /etc/ld.so.cache
		 *   6. Default multiarch system directories */
		size_t nb_flags1 = needed_by ? needed_by->flags1 : 0;
		fd = search_explicit_rpath(needed_by, nsid, name, buf, sizeof buf, 0);
		if (fd == -1 && __dl_env_path) {
			DL_DBG(D_LIBS, "find library=%s; searching LD_LIBRARY_PATH=%s", name, __dl_env_path);
			fd = audit_tier_path_open(needed_by, nsid, name, LA_SER_LIBPATH,
				__dl_env_path, buf, sizeof buf);
		}
		if (fd == -1)
			fd = search_explicit_rpath(needed_by, nsid, name, buf, sizeof buf, 1);
		if (fd == -1 && !(nb_flags1 & DF_1_NODEFLIB)) {
			__dl_ensure_sys_path();
			if (__dl_sys_path_custom) {
				DL_DBG(D_LIBS, "find library=%s; searching sys_path=%s", name, __dl_sys_path);
				fd = audit_tier_path_open(needed_by, nsid, name, LA_SER_DEFAULT,
					__dl_sys_path, buf, sizeof buf);
			}
			if (fd == -1) {
				DL_DBG(D_LIBS, "find library=%s; trying cache=/etc/ld.so.cache", name);
				fd = audit_tier_cache_open(needed_by, nsid, name, buf, sizeof buf);
			}
			if (fd == -1) {
				const char *fallback_path = __dl_sys_path_custom
					? __dl_default_sys_path : __dl_sys_path;
				DL_DBG(D_LIBS, "find library=%s; searching %s=%s", name,
					__dl_sys_path_custom ? "default_sys_path" : "sys_path",
					fallback_path);
				fd = audit_tier_path_open(needed_by, nsid, name, LA_SER_DEFAULT,
					fallback_path, buf, sizeof buf);
			}
		}
		if (fd >= 0) DL_DBG(D_LIBS, "found library=%s at %s", name, buf);
		else DL_DBG(D_LIBS, "failed to find library=%s", name);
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
			if (!p->shortname && pathname != name)
				p->shortname = strrchr(p->name, '/') + 1;
			close(fd);
			return p;
		}
	}
	map = __dl_noload ? 0 : __dl_map_library(fd, &temp_dso);
	close(fd);
	if (!map) return 0;

	/* Prevent mapping a second C library into the process when an explicit
	 * pathname was used. Requiring both __libc_start_main and stdin catches
	 * full C library images without false positives on interposition DSOs. */
	__dl_decode_dyn(&temp_dso);
	if (__dl_find_sym(&temp_dso, "__libc_start_main", 1).sym &&
	    __dl_find_sym(&temp_dso, "stdin", 1).sym) {
		__dl_unmap_library(&temp_dso);
		return __dl_load_library("libc.so", needed_by, nsid);
	}
	if (__dl_runtime && (temp_dso.flags1 & DF_1_NOOPEN)) {
		__dl_unmap_library(&temp_dso);
		__dl_error("Cannot dynamically open shared library %s (DF_1_NOOPEN)", pathname);
		longjmp(*__dl_rtld_fail, 1);
	}
	if (__dl_runtime && (temp_dso.flags1 & DF_1_PIE)) {
		__dl_unmap_library(&temp_dso);
		__dl_error("Cannot dynamically load position-independent executable %s (DF_1_PIE)", pathname);
		longjmp(*__dl_rtld_fail, 1);
	}
	if (!__dl_runtime && nsid < DL_NS_MAX)
		__dl_reclaim_gaps(&temp_dso);

	p = calloc(1, sizeof *p + strlen(pathname) + 1);
	if (!p) {
		__dl_unmap_library(&temp_dso);
		return 0;
	}
	memcpy(p, &temp_dso, sizeof temp_dso);
	p->dev = st.st_dev;
	p->ino = st.st_ino;
	p->needed_by = needed_by;
	p->name = p->buf;
	p->runtime_loaded = __dl_runtime;
	strcpy(p->name, pathname);
	if (pathname != name) p->shortname = strrchr(p->name, '/') + 1;

	if (p->tls.image && setup_dso_tls(p) < 0) {
		__dl_unmap_library(p);
		free(p);
		return 0;
	}

	p->nsid = nsid;
	if (!ns->tail) {
		ns->head = ns->tail = p;
	} else {
		ns->tail->next = p;
		p->prev = ns->tail;
		ns->tail = p;
	}

	__dl_parse_versions(p);

	if (DL_FDPIC) __dl_makefuncdescs(p);
	DL_DBG(D_FILES, "file=%s; generated link map base=%p nsid=%ld",
		p->name, p->base, (long)p->nsid);
	if (p->flags1 & ~KNOWN_DF1_MASK)
		DL_DBG(D_FILES, "file=%s; unhandled DT_FLAGS_1=0x%zx",
			p->name, p->flags1 & ~KNOWN_DF1_MASK);

	if (__dl_ldd_mode) {
		if (pathname == name)
			dprintf(1, "\t%s (%p)\n", name, p->base);
		else
			dprintf(1, "\t%s => %s (%p)\n", name, pathname, p->base);
	} else if (nsid < DL_NS_MAX && !ns->reserved) {
		__dl_audit_load_dso_auditors(p);
		__dl_audit_objopen_dso(p);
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
	size_t i, cnt = 0;

	if (p->deps) return;
	if (p == __dl_app_dso) {
		for (struct dso *q = p->next; q; q = q->next)
			cnt++;
	}
	for (i = 0; p->dynv[i]; i += 2)
		if (p->dynv[i] == DT_NEEDED) cnt++;

	p->deps = (p == __dl_app_dso && cnt < 2) ? __dl_builtin_deps :
		calloc(cnt + 1, sizeof *p->deps);
	if (!p->deps) {
		__dl_error("Error loading dependencies for %s", p->name);
		if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
		return;
	}
	cnt = 0;
	if (p == __dl_app_dso) {
		for (struct dso *q = p->next; q; q = q->next)
			p->deps[cnt++] = q;
	}
	for (i = 0; p->dynv[i]; i += 2) {
		if (p->dynv[i] != DT_NEEDED) continue;
		const char *depname = p->strings + p->dynv[i + 1];
		char dep_exp[PATH_MAX], orig_tmp[PATH_MAX];
		if (strchr(depname, '$')
		    && expand_origin_str(p, depname, 0, dep_exp, sizeof dep_exp, orig_tmp, sizeof orig_tmp) > 0)
			depname = dep_exp;
		struct dso *dep = __dl_load_library(depname, p, p->nsid);
		if (!dep) {
			if (__dl_ldd_mode) {
				if (!missing_seen(depname))
					dprintf(1, "\t%s => not found\n", depname);
				continue;
			}
			__dl_error("Error loading shared library %s: %m (needed by %s)",
				depname, p->name);
			if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
			continue;
		}
		p->deps[cnt++] = dep;
	}
	p->deps[cnt] = 0;
	p->ndeps_direct = cnt;
}

hidden void __dl_load_deps(struct dso *p)
{
	if (p->deps) return;
	for (; p; p = p->next)
		load_direct_deps(p);
}

hidden void __dl_extend_bfs_deps(struct dso *p)
{
	size_t i, j, cnt, ndeps_all;
	struct dso **tmp;

	int no_realloc = (__malloc_replaced && !p->runtime_loaded)
		|| p->deps == __dl_builtin_deps || p->deps == __dl_no_deps;

	if (p->bfs_built) return;
	ndeps_all = p->ndeps_direct;

	for (i = 0; p->deps[i]; i++)
		p->deps[i]->mark = 1;

	for (i = 0; p->deps[i]; i++) {
		struct dso *dep = p->deps[i];
		for (j = cnt = 0; j < dep->ndeps_direct; j++)
			if (!dep->deps[j]->mark) cnt++;
		tmp = no_realloc ?
			malloc(sizeof(*tmp) * (ndeps_all + cnt + 1)) :
			realloc(p->deps, sizeof(*tmp) * (ndeps_all + cnt + 1));
		if (!tmp) {
			__dl_error("Error recording dependencies for %s", p->name);
			if (__dl_runtime) longjmp(*__dl_rtld_fail, 1);
			continue;
		}
		if (no_realloc) {
			memcpy(tmp, p->deps, sizeof(*tmp) * (ndeps_all + 1));
			no_realloc = 0;
		}
		p->deps = tmp;
		for (j = 0; j < dep->ndeps_direct; j++) {
			if (dep->deps[j]->mark) continue;
			dep->deps[j]->mark = 1;
			p->deps[ndeps_all++] = dep->deps[j];
		}
		p->deps[ndeps_all] = 0;
	}
	p->bfs_built = 1;
	for (struct dso *q = __dl_ns[p->nsid].head; q; q = q->next)
		q->mark = 0;
	__dl_ldso.mark = 0;
}

hidden void __dl_load_preload(char *s)
{
	int tmp;
	char *z;
	for (z = s; *z; s = z) {
		for (; *s && (isspace((unsigned char)*s) || *s == ':'); s++);
		for (z = s; *z && !isspace((unsigned char)*z) && *z != ':'; z++);
		tmp = *z;
		*z = 0;
		struct dso *p = __dl_load_library(s, 0, LM_ID_BASE);
		if (p && p != &__dl_ldso)
			p->is_interpose = 1;
		*z = tmp;
	}
}

/* Rebuild a namespace's global symbol search chain so DF_1_INTERPOSE and
 * LD_PRELOAD objects precede normal global objects while preserving load order. */
hidden void __dl_rebuild_syms(struct dso_ns *ns)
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
	DL_DBG(D_SCOPES, "scope update: head=%s tail=%s",
		ns->syms_head ? ns->syms_head->name : "(null)",
		ns->syms_tail ? ns->syms_tail->name : "(null)");
}
