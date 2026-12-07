#include "dynlink_impl.h"

hidden struct audit_mod __dl_auditors[AUDIT_NS_MAX];
hidden size_t __dl_nauditors;

static uintptr_t *audit_ns_cookie(size_t aud_idx, Lmid_t nsid)
{
	if (nsid >= 0 && nsid < DL_NS_MAX && __dl_ns[nsid].head)
		return &__dl_ns[nsid].head->audit_cookie[aud_idx];
	if (nsid == LM_ID_BASE && __dl_app_dso)
		return &__dl_app_dso->audit_cookie[aud_idx];
	return &__dl_auditors[aud_idx].ns_cookie[nsid];
}

static void audit_activity_one(size_t i, Lmid_t nsid, unsigned int flag)
{
	if (!__dl_auditors[i].active || !__dl_auditors[i].la_activity) return;
	if (nsid < 0 || nsid >= DL_NS_MAX || __dl_ns[nsid].reserved) return;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return;
	uintptr_t *cookie = audit_ns_cookie(i, nsid);
	if (!*cookie && __dl_ns[nsid].head)
		*cookie = (uintptr_t)__dl_ns[nsid].head;
	self->audit_depth++;
	__dl_auditors[i].la_activity(cookie, flag);
	self->audit_depth--;
}

hidden void __dl_audit_activity(Lmid_t nsid, unsigned int flag)
{
	if (!__dl_nauditors || nsid < 0 || nsid >= DL_NS_MAX || __dl_ns[nsid].reserved)
		return;
	if (__pthread_self()->audit_depth) return;
	for (size_t i = 0; i < __dl_nauditors; i++)
		audit_activity_one(i, nsid, flag);
}

hidden const char *__dl_audit_objsearch(struct dso *needed_by, const char *name,
	unsigned int ser_flag, char *out_buf, size_t out_sz)
{
	if (!__dl_nauditors || !name || !out_buf || !out_sz) return name;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return name;

	const char *cur = name;
	for (size_t i = 0; i < __dl_nauditors; i++) {
		if (!__dl_auditors[i].active || !__dl_auditors[i].la_objsearch) continue;
		uintptr_t *cookie = needed_by ? &needed_by->audit_cookie[i]
			: audit_ns_cookie(i, LM_ID_BASE);
		self->audit_depth++;
		char *ret = __dl_auditors[i].la_objsearch(cur, cookie, ser_flag);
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
	if (!__dl_auditors[i].active) return;
	if (!p || p->nsid < 0 || p->nsid >= DL_NS_MAX || __dl_ns[p->nsid].reserved)
		return;
	if (p->audit_opened_mask & (1U << i)) return;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return;

	p->audit_opened_mask |= (1U << i);
	if (!p->audit_cookie[i])
		p->audit_cookie[i] = (uintptr_t)p;
	if (__dl_auditors[i].la_objopen) {
		self->audit_depth++;
		unsigned int flg = __dl_auditors[i].la_objopen(
			(struct link_map *)p, p->nsid, &p->audit_cookie[i]);
		self->audit_depth--;
		p->audit_flags[i] = flg & (LA_FLG_BINDTO | LA_FLG_BINDFROM);
	}
}

hidden void __dl_audit_objopen_dso(struct dso *p)
{
	if (!__dl_nauditors || !p || p->nsid < 0 || p->nsid >= DL_NS_MAX || __dl_ns[p->nsid].reserved)
		return;
	if (__pthread_self()->audit_depth) return;
	for (size_t i = 0; i < __dl_nauditors; i++)
		audit_objopen_one(i, p);
}

hidden void __dl_audit_objclose_dso(struct dso *p)
{
	if (!__dl_nauditors || !p || p->nsid < 0 || p->nsid >= DL_NS_MAX || __dl_ns[p->nsid].reserved)
		return;
	if (!p->audit_opened_mask) return;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return;
	for (size_t i = 0; i < __dl_nauditors; i++) {
		if (!__dl_auditors[i].active || !(p->audit_opened_mask & (1U << i)))
			continue;
		p->audit_opened_mask &= ~(1U << i);
		if (__dl_auditors[i].la_objclose) {
			self->audit_depth++;
			__dl_auditors[i].la_objclose(&p->audit_cookie[i]);
			self->audit_depth--;
		}
	}
}

hidden void __dl_audit_preinit(void)
{
	if (!__dl_nauditors || !__dl_app_dso) return;
	pthread_t self = __pthread_self();
	if (self->audit_depth) return;
	for (size_t i = 0; i < __dl_nauditors; i++) {
		if (!__dl_auditors[i].active || !__dl_auditors[i].la_preinit) continue;
		self->audit_depth++;
		__dl_auditors[i].la_preinit(&__dl_app_dso->audit_cookie[i]);
		self->audit_depth--;
	}
}

hidden size_t __dl_audit_symbind(struct dso *ref, struct dso *def_dso, Sym *def_sym,
	size_t sym_val, const char *name, unsigned int initial_flags)
{
	if (!__dl_nauditors || !def_dso || !def_sym) return sym_val;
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

	for (size_t i = 0; i < __dl_nauditors; i++) {
		if (!__dl_auditors[i].active) continue;
#if UINTPTR_MAX > 0xffffffff
		if (!__dl_auditors[i].la_symbind64) continue;
#else
		if (!__dl_auditors[i].la_symbind32) continue;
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
		uintptr_t ret = __dl_auditors[i].la_symbind64(
			(Elf64_Sym *)&sym_copy, ndx, refcook, defcook, &flags, name);
#else
		uintptr_t ret = __dl_auditors[i].la_symbind32(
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

static void *aud_sym_addr(struct dso *aud, const char *name)
{
	struct symdef def = __dl_find_sym_single(aud, name, 1, 0);
	if (!def.sym) return 0;
	if (DL_FDPIC && (def.sym->st_info & 0xf) == STT_FUNC)
		return aud->funcdescs + (def.sym - aud->syms);
	return laddr(aud, def.sym->st_value);
}

static void audit_cleanup_ns(Lmid_t aud_nsid, size_t orig_tls_cnt, size_t orig_tls_offset,
	struct tls_module *orig_tls_tail, size_t orig_tls_align,
	size_t orig_static_tls_offset, struct dso *orig_lazy_head)
{
	struct dso_ns *ans = &__dl_ns[aud_nsid];

	for (struct dso **lp = &__dl_lazy_head; *lp;) {
		if ((*lp)->nsid == aud_nsid) *lp = (*lp)->lazy_next;
		else lp = &(*lp)->lazy_next;
	}
	for (struct dso *p = ans->head, *next; p; p = next) {
		next = p->next;
		if (p->tls_id > 0 && p->tls_id <= orig_tls_cnt)
			__dl_release_tls_slot(p->tls_id, orig_tls_offset);
		__dl_free_dso(p);
	}
	__dl_rollback_tls(orig_tls_tail, orig_tls_cnt, orig_tls_offset,
		orig_tls_align, orig_static_tls_offset);
	if (!orig_lazy_head) __dl_lazy_head = 0;
	*ans = (struct dso_ns){ 0 };
}

/* Load an rtld-audit module into its own dedicated audit namespace
 * (DL_NS_MAX + auditor_index) so its symbol bindings remain isolated from the
 * application's namespaces while self->audit_depth suppresses recursive hooks. */
static void load_audit_module(const char *name, struct dso *req_by, int is_dt_audit)
{
	if (!name || !*name) return;
	if (libc.secure && is_dt_audit && strchr(name, '/')) {
		__dl_dbg_warn("object '%s' rejected in DT_AUDIT/DT_DEPAUDIT under secure execution", name);
		return;
	}
	if (__dl_nauditors >= AUDIT_NS_MAX) {
		__dl_dbg_warn("audit module limit exceeded; ignoring '%s'", name);
		return;
	}

	pthread_t self = __pthread_self();
	self->audit_depth++;

	int saved_ldso_fail = __dl_ldso_fail;
	jmp_buf *saved_rtld_fail = __dl_rtld_fail;
	jmp_buf aud_jb;
	__dl_ldso_fail = 0;

	Lmid_t aud_nsid = DL_NS_MAX + (Lmid_t)__dl_nauditors;
	struct dso_ns *volatile ans = &__dl_ns[aud_nsid];
	struct tls_module *orig_tls_tail = __dl_tls_tail;
	size_t orig_tls_cnt = __dl_tls_cnt;
	size_t orig_tls_offset = __dl_tls_offset;
	size_t orig_tls_align = __dl_tls_align;
	size_t orig_static_tls_offset = __dl_static_tls_offset;
	struct dso *orig_lazy_head = __dl_lazy_head;
	*ans = (struct dso_ns){ .active = 1, .reserved = 1 };

	__dl_rtld_fail = &aud_jb;
	if (setjmp(aud_jb)) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		__dl_dbg_warn("object '%s' cannot be loaded as audit interface; ignored", name);
		goto restore;
	}

	struct dso *nb = (!libc.secure && req_by) ? req_by : 0;
	struct dso *aud = __dl_load_library(name, nb, aud_nsid);
	if (!aud || aud == &__dl_ldso) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		__dl_dbg_warn("object '%s' cannot be loaded as audit interface; ignored", name);
		goto restore;
	}

	for (size_t k = 0; k < __dl_nauditors; k++) {
		if (__dl_auditors[k].active && __dl_auditors[k].dso
		    && __dl_auditors[k].dso->dev == aud->dev && __dl_auditors[k].dso->ino == aud->ino) {
			audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
				orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
			goto restore;
		}
	}

	__dl_load_deps(aud);
	__dl_extend_bfs_deps(aud);
	for (struct dso *q = ans->head; q; q = q->next) {
		q->in_syms = 1;
		q->nodelete = 1;
		__dl_check_verneed(q);
	}
	__dl_rebuild_syms(ans);

	if (__dl_ldso_fail) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		__dl_dbg_warn("object '%s' audit dependencies unresolved; ignored", name);
		goto restore;
	}

	unsigned int (*fn_ver)(unsigned int) =
		(unsigned int (*)(unsigned int))aud_sym_addr(aud, "la_version");
	if (!fn_ver) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		__dl_dbg_warn("audit module '%s' does not define la_version; ignored", name);
		goto restore;
	}

	__dl_reloc_one(aud);
	if (__dl_ldso_fail) {
		audit_cleanup_ns(aud_nsid, orig_tls_cnt, orig_tls_offset,
			orig_tls_tail, orig_tls_align, orig_static_tls_offset, orig_lazy_head);
		__dl_dbg_warn("audit module '%s' relocation failed; ignored", name);
		goto restore;
	}

	if (__dl_initial_tls_ready) {
		int need_tls = 0;
		for (struct dso *q = ans->head; q; q = q->next) {
			if (q->tls_id > 0) {
				need_tls = 1;
				break;
			}
		}
		__dl_update_tls_size();
		if (need_tls) {
			uintptr_t *slab = 0;
			if (__dl_tls_cnt > __dl_dtv_installed_cnt) {
				size_t nth = (size_t)libc.threads_minus_1 + 1;
				slab = calloc(nth * (__dl_tls_cnt + 1), sizeof(uintptr_t));
				if (!slab) longjmp(aud_jb, 1);
			}
			__dl_install_new_tls(slab);
		}
	}

	struct dso **cq = __dl_queue_ctors(aud);
	if (cq) {
		__dl_do_init_fini(cq);
		free(cq);
	}

	unsigned int ver = fn_ver(LAV_CURRENT);
	if (ver == 0 || ver > LAV_CURRENT) {
		__dl_dbg_warn("audit module '%s' returned unsupported version %u (LAV_CURRENT=%u); ignored",
			name, ver, (unsigned)LAV_CURRENT);
		ans->active = 0;
		ans->reserved = 0;
		goto restore;
	}

	size_t idx = __dl_nauditors++;
	struct audit_mod *m = &__dl_auditors[idx];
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

	__dl_rtld_fail = saved_rtld_fail;
	__dl_ldso_fail = saved_ldso_fail;
	self->audit_depth--;

	for (int ns = 0; ns < DL_NS_MAX; ns++) {
		if (!__dl_ns[ns].active || __dl_ns[ns].reserved || !__dl_ns[ns].head)
			continue;
		int any_existing = 0;
		for (struct dso *q = __dl_ns[ns].head; q; q = q->next) {
			if (q != req_by && !q->unloading) {
				any_existing = 1;
				break;
			}
		}
		int is_req_ns = (req_by && req_by->nsid == ns);
		if (!any_existing && !is_req_ns) continue;
		audit_activity_one(idx, ns, LA_ACT_ADD);
		for (struct dso *q = __dl_ns[ns].head; q; q = q->next) {
			if (q != req_by && !q->unloading)
				audit_objopen_one(idx, q);
		}
		if (__dl_runtime && !is_req_ns)
			audit_activity_one(idx, ns, LA_ACT_CONSISTENT);
	}
	return;

restore:
	__dl_rtld_fail = saved_rtld_fail;
	__dl_ldso_fail = saved_ldso_fail;
	self->audit_depth--;
}

hidden void __dl_load_audit_list(const char *list, struct dso *req_by, int is_dt_audit)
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

hidden void __dl_audit_load_dso_auditors(struct dso *p)
{
	if (!p || __dl_ldd_mode) return;
	if (p->dt_audit) __dl_load_audit_list(p->dt_audit, p, 1);
	if (p->dt_depaudit) __dl_load_audit_list(p->dt_depaudit, p, 1);
}
