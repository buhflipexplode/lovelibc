#include "dynlink_impl.h"

hidden int __dl_invalid_handle(void *h)
{
	if (!h) {
		__dl_error("Invalid library handle %p", h);
		return 1;
	}
	for (int n = 0; n < TOTAL_NS_MAX; n++) {
		for (struct dso *p = __dl_ns[n].head; p; p = p->next)
			if (h == p) return 0;
	}
	__dl_error("Invalid library handle %p", h);
	return 1;
}

hidden struct dso *__dl_addr2dso(size_t a)
{
	struct dso *p;
	size_t i;
	if (DL_FDPIC) {
		for (int n = 0; n < TOTAL_NS_MAX; n++) {
			for (p = __dl_ns[n].head; p; p = p->next) {
				i = count_syms(p);
				if (a - (size_t)p->funcdescs < i * sizeof(*p->funcdescs))
					return p;
			}
		}
	}
	for (int n = 0; n < TOTAL_NS_MAX; n++) {
		for (p = __dl_ns[n].head; p; p = p->next) {
			if (DL_FDPIC && p->loadmap) {
				for (i = 0; i < p->loadmap->nsegs; i++) {
					if (a - p->loadmap->segs[i].p_vaddr
					    < p->loadmap->segs[i].p_memsz)
						return p;
				}
			} else {
				Phdr *ph = p->phdr;
				size_t phcnt = p->phnum;
				size_t entsz = p->phentsize;
				size_t base = (size_t)p->base;
				for (; phcnt--; ph = (void *)((char *)ph + entsz)) {
					if (ph->p_type != PT_LOAD) continue;
					if (a - base - ph->p_vaddr < ph->p_memsz)
						return p;
				}
				if (a - (size_t)p->map < p->map_len)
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
	struct symdef def = { 0 };
	struct dso *caller = 0;

	*is_ifunc = 0;
	if (out_def) *out_def = def;
	if (out_caller) *out_caller = 0;
	if (!s) {
		__dl_error("Invalid symbol name (NULL)");
		return 0;
	}
	if (has_ver) {
		if (!v) {
			__dl_error("undefined symbol: %s, version (null)", s);
			return 0;
		}
		req.mode = SYMVER_DLVSYM;
		req.name = v;
		req.hash = sysv_hash(v);
	}
	DL_DBG(D_SYMBOLS, "dlsym lookup=%s ver=%s handle=%p",
		s, has_ver ? v : "(none)", (void *)p);

	if (ra && (__dl_nauditors > 0 || p == RTLD_DEFAULT || p == RTLD_NEXT))
		caller = __dl_addr2dso((size_t)ra);

	if (p == __dl_ns[0].head) {
		def = __dl_find_sym_ns(LM_ID_BASE, s, 0, &req);
	} else if (p == RTLD_DEFAULT) {
		Lmid_t nsid = caller ? caller->nsid : LM_ID_BASE;
		if (caller && caller->deep_scope)
			def = __dl_find_sym_ver(caller->deep_scope, s, 0, 1, &req);
		if (!def.sym)
			def = __dl_find_sym_ns(nsid, s, 0, &req);
	} else if (p == RTLD_NEXT) {
		Lmid_t nsid = caller ? caller->nsid : LM_ID_BASE;
		if (caller && caller->deep_scope) {
			def = __dl_find_sym_deep_next(caller->deep_scope, caller, s, &req);
		} else {
			struct dso *start = caller ? caller : __dl_ns[nsid].syms_head;
			if (start && start->in_syms && start->syms_next)
				def = __dl_find_sym_ver(start->syms_next, s, 0, 0, &req);
			if (!def.sym && caller && (!caller->in_syms || caller->runtime_loaded) && caller->deps) {
				for (size_t i = 0; caller->deps[i]; i++) {
					if (caller->deps[i] == caller) continue;
					def = __dl_find_sym_single(caller->deps[i], s, 0, &req);
					if (def.sym) break;
				}
			}
		}
		if (!def.sym && nsid > 0)
			def = __dl_find_sym_single(&__dl_ldso, s, 0, &req);
	} else if (__dl_invalid_handle(p)) {
		return 0;
	} else {
		def = __dl_find_sym_ver(p, s, 0, 1, &req);
	}

	if (!def.sym) {
		if (has_ver)
			__dl_error("undefined symbol: %s, version %s", s, v);
		else
			__dl_error("Symbol not found: %s", s);
		return 0;
	}
	if (__dl_runtime && ra && (p == RTLD_DEFAULT || p == RTLD_NEXT)
	    && def.dso && def.dso->runtime_loaded)
		__dl_add_sym_dep(caller, def.dso);

	if ((def.sym->st_info & 0xf) == STT_TLS)
		return __tls_get_addr((tls_mod_off_t[]){ def.dso->tls_id, def.sym->st_value - DTP_OFFSET });

	if (out_def) *out_def = def;
	if (out_caller) *out_caller = caller;
	if (DL_FDPIC && (def.sym->st_info & 0xf) == STT_FUNC)
		return def.dso->funcdescs + (def.sym - def.dso->syms);
	if (def.sym->st_shndx != SHN_UNDEF
	    && (def.sym->st_info & 0xf) == STT_GNU_IFUNC && !__dl_ldd_mode)
		*is_ifunc = 1;
	void *resolved = laddr(def.dso, def.sym->st_value);
	DL_DBG(D_BINDINGS, "dlsym bound `%s' to %s (%p)", s, def.dso->name, resolved);
	return resolved;
}

static void *dlsym_common(void *restrict p, const char *restrict s,
	const char *restrict v, int has_ver, void *restrict ra)
{
	void *res;
	int is_ifunc;
	struct symdef def = { 0 };
	struct dso *caller = 0;

	int locked = dl_rdlock();
	res = do_dlsym(p, s, v, has_ver, ra, &is_ifunc, &def, &caller);
	dl_unlock(locked);

	if (is_ifunc) {
		if (!res) {
			__dl_error("Error resolving IFUNC symbol %s: null resolver address", s);
			return 0;
		}
		res = __call_ifunc_resolver((uintptr_t)res);
		if (!res) {
			__dl_error("Error resolving IFUNC symbol %s: resolver returned NULL", s);
			return 0;
		}
	}
	if (res && def.sym && def.dso && __dl_nauditors > 0)
		res = (void *)__dl_audit_symbind(caller, def.dso, def.sym,
			(size_t)res, s, LA_SYMB_DLSYM);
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
	if (l < 4 || l == redir_sz) return s;
	if (s[l - 2] == '_' && s[l - 1] == 'r') {
		l -= 2;
		suffix2 = s + l;
	}
	if (l < 4) return s;
	suffix = !strcmp(s + l - 4, "time") ? "64" : "_time64";

	snprintf(redir, redir_sz, "__%.*s%s%s", (int)l, s, suffix, suffix2);
	if (__dl_find_sym_single(&__dl_ldso, redir, 1, 0).sym) return redir;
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

static int is_libc_basename(const char *base)
{
	return base && !strncmp(base, "libc.so", 7) && (!base[7] || base[7] == '.');
}

/* When PT_INTERP points to a compatibility loader symlink (such as
 * /lib64/ld-linux-x86-64.so.2 -> libc.so), chase up to 8 symlink hops once so
 * dladdr() on C library functions reports the underlying libc.so path. */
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

	const char *name = __dl_ldso.name;
	const char *slash = name ? strrchr(name, '/') : 0;
	const char *base = slash ? slash + 1 : name;
	if (is_libc_basename(base)) {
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
				if (is_libc_basename(cs ? cs + 1 : cur)) {
					memcpy(buf, cur, strlen(cur) + 1);
					cached = buf;
					break;
				}
			}
		}
		if (!cached) cached = __dl_ldso.shortname ? __dl_ldso.shortname : name;
	} else {
		cached = __dl_ldso.shortname ? __dl_ldso.shortname : name;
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

	int locked = dl_rdlock();
	p = __dl_addr2dso(addr);
	if (!p) {
		dl_unlock(locked);
		return 0;
	}

	sym = p->syms;
	strings = p->strings;
	nsym = (p->syms && (p->hashtab || p->ghashtab)) ? count_syms(p) : 0;

	if (DL_FDPIC) {
		size_t idx = (addr - (size_t)p->funcdescs) / sizeof(*p->funcdescs);
		if (idx < nsym && (sym[idx].st_info & 0xf) == STT_FUNC) {
			best = (size_t)(p->funcdescs + idx);
			bestsym = sym + idx;
		}
	}

	if (!best) {
		for (; nsym; nsym--, sym++) {
			unsigned type = sym->st_info & 0xf;
			unsigned bind = sym->st_info >> 4;
			unsigned vis = sym->st_other & 3;
			if (!sym->st_value
			    || sym->st_shndx == SHN_ABS
			    || type == STT_TLS
			    || !(1 << type & OK_TYPES)
			    || !(1 << bind & OK_BINDS)
			    || vis == STV_HIDDEN
			    || vis == STV_INTERNAL)
				continue;
			size_t symaddr = (size_t)laddr(p, sym->st_value);
			if (symaddr > addr || symaddr <= best)
				continue;
			if (sym->st_size == 0 || sym->st_shndx == SHN_UNDEF) {
				if (addr != symaddr)
					continue;
			} else if (addr - symaddr >= sym->st_size) {
				continue;
			}
			best = symaddr;
			bestsym = sym;
			if (addr == symaddr)
				break;
		}
	}

	info->dli_fname = (p == &__dl_ldso) ? ldso_dladdr_fname() : p->name;
	info->dli_fbase = p->map;

	if (!best) {
		info->dli_sname = 0;
		info->dli_saddr = 0;
		bestsym = 0;
	} else {
		if (DL_FDPIC && (bestsym->st_info & 0xf) == STT_FUNC)
			best = (size_t)(p->funcdescs + (bestsym - p->syms));
		info->dli_sname = strings + bestsym->st_name;
		info->dli_saddr = (void *)best;
	}

	if (flags == RTLD_DL_SYMENT)
		*(const Sym **)extra_info = bestsym;
	else if (flags == RTLD_DL_LINKMAP)
		*(struct link_map **)extra_info = (struct link_map *)p;

	dl_unlock(locked);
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
	if (!addr || !result)
		return -1;

	int ret = -1;
	int locked = dl_rdlock();
	for (int n = 0; n < TOTAL_NS_MAX && ret < 0; n++) {
		for (struct dso *p = __dl_ns[n].head; p; p = p->next) {
			if (DL_FDPIC && p->loadmap) {
				uintptr_t min_start = UINTPTR_MAX, max_end = 0;
				int hit = 0;
				for (size_t i = 0; i < p->loadmap->nsegs; i++) {
					uintptr_t s = p->loadmap->segs[i].addr;
					uintptr_t m = p->loadmap->segs[i].p_memsz;
					if (!m) continue;
					if (s < min_start) min_start = s;
					if (s + m > max_end) max_end = s + m;
					if ((uintptr_t)addr - s < m) hit = 1;
				}
				if (hit) {
					*result = (struct dl_find_object){ 0 };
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
	dl_unlock(locked);
	return ret;
}

static const char *get_dso_origin(struct dso *p)
{
	char tmp[PATH_MAX];
	const char *path = 0;
	if (p->origin) return p->origin;
	if (p == __dl_app_dso) {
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
		len = (size_t)(slash - path);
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
		__dl_fixup_rpath(p, rbuf, sizeof rbuf);
	__dl_ensure_sys_path();

	const char *rp = p->rpath ? p->rpath : p->rpath_orig;
	const char *lists[3];
	if (p->has_runpath) {
		lists[0] = __dl_env_path;
		lists[1] = rp;
		lists[2] = __dl_sys_path;
	} else {
		lists[0] = rp;
		lists[1] = __dl_env_path;
		lists[2] = __dl_sys_path;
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
		__dl_error("Buffer too small for RTLD_DI_SERINFO");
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
	int self_owns = (__dl_wrlock_owner && __dl_wrlock_owner == __pthread_self());

	if (!self_owns) {
		if (need_wrlock) pthread_rwlock_wrlock(&__dl_lock);
		else pthread_rwlock_rdlock(&__dl_lock);
	}

	if (__dl_invalid_handle(h)) goto out;
	if (!res) {
		__dl_error("Invalid NULL argument to dlinfo");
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
			__dl_error("Cannot determine origin for %s", p->name ? p->name : "(null)");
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
		__dl_error("Unsupported dlinfo request %d", req);
		break;
	}

	if (rc >= 0) __pthread_self()->dlerror_flag = 0;
out:
	if (!self_owns) pthread_rwlock_unlock(&__dl_lock);
	return rc;
}

int dl_iterate_phdr(int (*callback)(struct dl_phdr_info *info, size_t size, void *data), void *data)
{
	struct dso *current;
	struct dl_phdr_info info;
	int ret = 0;
	int ns = 0;

	for (current = __dl_ns[0].head; current;) {
		info.dlpi_addr      = (uintptr_t)current->base;
		info.dlpi_name      = current->name;
		info.dlpi_phdr      = current->phdr;
		info.dlpi_phnum     = current->phnum;
		info.dlpi_adds      = __dl_gencnt;
		info.dlpi_subs      = __dl_gencnt_subs;
		info.dlpi_tls_modid = current->tls_id;
		info.dlpi_tls_data  = !current->tls_id ? 0 :
			__tls_get_addr((tls_mod_off_t[]){ current->tls_id, 0 });

		ret = callback(&info, sizeof info, data);
		if (ret != 0) break;

		int locked = dl_rdlock();
		current = current->next;
		while (!current && ++ns < DL_NS_MAX) {
			if (__dl_ns[ns].active && !__dl_ns[ns].reserved)
				current = __dl_ns[ns].head;
		}
		dl_unlock(locked);
	}
	return ret;
}
