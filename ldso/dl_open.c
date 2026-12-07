#include "dynlink_impl.h"

static void prepare_lazy(struct dso *p)
{
	size_t dyn[DYN_CNT], n;
	decode_vec(p->dynv, dyn, DYN_CNT);
	if (__dl_env_bind_now || dyn[DT_BIND_NOW] ||
	    (p->flags & DF_BIND_NOW) || (p->flags1 & DF_1_NOW))
		return;
	n = dyn[DT_RELSZ] / 2 + dyn[DT_RELASZ] / 3 + dyn[DT_PLTRELSZ] / 2 + 1;
	if (NEED_MIPS_GOT_RELOCS) {
		size_t j = 0; search_vec(p->dynv, &j, DT_MIPS_GOTSYM);
		size_t i = 0; search_vec(p->dynv, &i, DT_MIPS_SYMTABNO);
		n += i - j;
	}
	p->lazy = calloc(n, 3 * sizeof(size_t));
	if (!p->lazy) {
		__dl_error("Error preparing lazy relocation for %s: %m", p->name);
		longjmp(*__dl_rtld_fail, 1);
	}
	p->lazy_next = __dl_lazy_head;
	__dl_lazy_head = p;
}

static void *dlopen_ns(Lmid_t nsid_arg, const char *file, int mode, int caller_detect, void *ra)
{
	Lmid_t volatile nsid = nsid_arg;
	struct dso *volatile p, *orig_tail, *orig_lazy_head, *next;
	struct dso_ns *volatile ns = 0;
	struct tls_module *orig_tls_tail;
	size_t orig_tls_cnt, orig_tls_offset, orig_tls_align;
	size_t orig_static_tls_offset;
	size_t i;
	int cs;
	jmp_buf jb;
	jmp_buf *volatile saved_rtld_fail = __dl_rtld_fail;
	struct dso **volatile ctor_queue = 0;
	int volatile was_empty = 0;
	int volatile add_notified = 0;
	int volatile wrlock_acquired = 0;

	if (!caller_detect && nsid == LM_ID_BASE && !file)
		return __dl_ns[LM_ID_BASE].head;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	wrlock_acquired = dl_wrlock_enter();

	if (caller_detect) {
		struct dso *caller = ra ? __dl_addr2dso((size_t)ra) : 0;
		nsid = caller ? caller->nsid : LM_ID_BASE;
		if (!file) {
			p = __dl_ns[nsid].head;
			dl_wrlock_leave(wrlock_acquired);
			pthread_setcancelstate(cs, 0);
			return p;
		}
	}

	_r_debug.r_state = RT_ADD;
	_dl_debug_state();

	p = 0;
	if (__dl_shutting_down) {
		__dl_error("Cannot dlopen while program is exiting.");
		goto end;
	}
	if (nsid == LM_ID_NEWLM) {
		Lmid_t free_ns = -1;
		for (Lmid_t k = 1; k < DL_NS_MAX; k++) {
			if (!__dl_ns[k].active && !__dl_ns[k].reserved) {
				free_ns = k;
				break;
			}
		}
		if (free_ns < 0) {
			__dl_error("No free dynamic linker namespaces");
			goto end;
		}
		nsid = free_ns;
	} else {
		if (nsid < 0 || nsid >= TOTAL_NS_MAX || !__dl_ns[nsid].active
		    || (!caller_detect && (nsid >= DL_NS_MAX || __dl_ns[nsid].reserved))) {
			__dl_error("Invalid namespace %ld", (long)nsid);
			goto end;
		}
	}
	ns = &__dl_ns[nsid];
	was_empty = !ns->head;
	orig_tls_tail = __dl_tls_tail;
	orig_tls_cnt = __dl_tls_cnt;
	orig_tls_offset = __dl_tls_offset;
	orig_tls_align = __dl_tls_align;
	orig_static_tls_offset = __dl_static_tls_offset;
	orig_lazy_head = __dl_lazy_head;
	orig_tail = ns->tail;
	__dl_noload = mode & RTLD_NOLOAD;

	__dl_rtld_fail = &jb;
	if (setjmp(*__dl_rtld_fail)) {
		/* Roll back all partially loaded DSOs, symbol scopes, and TLS slots. */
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
			__dl_audit_activity(nsid, LA_ACT_DELETE);
			for (p = first_new; p; p = p->next)
				__dl_audit_objclose_dso(p);
		}
		ns->tail = orig_tail;
		if (orig_tail) orig_tail->next = 0;
		else {
			ns->head = 0;
			ns->active = 0;
		}
		__dl_rebuild_syms(ns);
		for (p = first_new; p; p = next) {
			next = p->next;
			if (p == &__dl_ldso) {
				__dl_ldso.prev = __dl_ldso.next = 0;
				continue;
			}
			if (p->tls_id > 0 && p->tls_id <= orig_tls_cnt)
				__dl_release_tls_slot(p->tls_id, orig_tls_offset);
			__dl_free_dso(p);
		}
		free(ctor_queue);
		ctor_queue = 0;
		__dl_rollback_tls(orig_tls_tail, orig_tls_cnt, orig_tls_offset,
			orig_tls_align, orig_static_tls_offset);
		__dl_lazy_head = orig_lazy_head;
		p = 0;
		goto end;
	} else {
		if (!__dl_noload && nsid < DL_NS_MAX && !__dl_ns[nsid].reserved && __dl_nauditors > 0) {
			__dl_audit_activity(nsid, LA_ACT_ADD);
			add_notified = 1;
		}
		struct dso *nb = ns->head ? ns->head : __dl_ns[0].head;
		p = __dl_load_library(file, nb, nsid);
	}

	if (!p) {
		__dl_error(__dl_noload ?
			"Library %s is not already loaded" :
			"Error loading shared library %s: %m",
			file);
		goto end;
	}

	__dl_load_deps(p);
	if (nsid == LM_ID_BASE && __dl_ldso_referenced && !__dl_ldso.prev)
		__dl_attach_ldso_to_base_ns();
	__dl_extend_bfs_deps(p);
	struct dso *first_new = orig_tail ? orig_tail->next : ns->head;
	for (struct dso *q = first_new; q; q = q->next)
		__dl_check_verneed(q);
	if (!p->ver_checked)
		__dl_check_verneed(p);
	if (mode & RTLD_DEEPBIND) {
		for (struct dso *q = first_new; q; q = q->next)
			q->deep_scope = p;
	}
	pthread_mutex_lock(&__dl_init_fini_lock);
	int constructed = p->constructed;
	pthread_mutex_unlock(&__dl_init_fini_lock);
	if (!constructed) ctor_queue = __dl_queue_ctors(p);
	if (!p->relocated && (mode & RTLD_LAZY)) {
		prepare_lazy(p);
		for (i = 0; p->deps[i]; i++)
			if (!p->deps[i]->relocated)
				prepare_lazy(p->deps[i]);
	}
	if (!p->relocated || (mode & RTLD_GLOBAL) || (nsid > 0 && was_empty) || (p->flags1 & DF_1_GLOBAL)) {
		/* Expose new objects in namespace scope during relocation so mutual
		 * references resolve; RTLD_LOCAL entries are reverted afterwards. */
		if ((p != &__dl_ldso || nsid == LM_ID_BASE) && !p->in_syms) {
			p->in_syms = 1;
			p->tmp_syms = 1;
		}
		for (i = 0; p->deps[i]; i++) {
			struct dso *dep = p->deps[i];
			if (dep == &__dl_ldso && nsid != LM_ID_BASE) continue;
			if (!dep->in_syms) {
				dep->in_syms = 1;
				dep->tmp_syms = 1;
			}
		}
		__dl_rebuild_syms(ns);
	}
	if (!p->relocated)
		__dl_reloc_all(p);

	for (struct dso *q = ns->head; q; q = q->next) {
		if (q->tmp_syms) {
			q->tmp_syms = 0;
			if (!(mode & RTLD_GLOBAL) && !(q->flags1 & DF_1_GLOBAL)
			    && !(nsid > 0 && was_empty))
				q->in_syms = 0;
		}
	}
	__dl_rebuild_syms(ns);

	/* Resolve deferred lazy relocations only after final scope commit so
	 * earlier libraries never bind to reverted RTLD_LOCAL symbols. */
	__dl_redo_lazy_relocs();

	int need_tls_install = 0;
	for (struct dso *q = first_new; q; q = q->next) {
		if (q->tls_id > 0) {
			need_tls_install = 1;
			break;
		}
	}
	__dl_update_tls_size();
	if (need_tls_install) {
		uintptr_t *newdtv_slab = 0;
		if (__dl_tls_cnt > __dl_dtv_installed_cnt) {
			size_t nth = (size_t)libc.threads_minus_1 + 1;
			newdtv_slab = calloc(nth * (__dl_tls_cnt + 1), sizeof(uintptr_t));
			if (!newdtv_slab) {
				__dl_error("Out of memory allocating DTV");
				longjmp(*__dl_rtld_fail, 1);
			}
		}
		__dl_install_new_tls(newdtv_slab);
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
	__dl_rtld_fail = saved_rtld_fail;
	_r_debug.r_state = RT_CONSISTENT;
	_dl_debug_state();
	if (p) __dl_gencnt++;
	if (wrlock_acquired) {
		dl_wrlock_leave(1);
		if (add_notified || (p && !__dl_noload && nsid < DL_NS_MAX
		    && !__dl_ns[nsid].reserved && __dl_nauditors > 0))
			__dl_audit_activity(nsid, LA_ACT_CONSISTENT);
	}
	if (ctor_queue) {
		__dl_do_init_fini(ctor_queue);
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
		__dl_error("Invalid namespace (NULL file)");
		return 0;
	}
	if (mode & RTLD_GLOBAL) {
		__dl_error("Invalid mode (RTLD_GLOBAL not allowed with dlmopen)");
		return 0;
	}
	if (!(mode & (RTLD_LAZY | RTLD_NOW))) {
		__dl_error("Invalid mode (neither RTLD_LAZY nor RTLD_NOW specified)");
		return 0;
	}
	if (nsid != LM_ID_NEWLM && (nsid < 0 || nsid >= DL_NS_MAX)) {
		__dl_error("Invalid namespace %ld", (long)nsid);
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
	if (dyn[0] & (1 << DT_FINI_ARRAY)) {
		size_t n = dyn[DT_FINI_ARRAYSZ] / sizeof(size_t);
		size_t *fn = (size_t *)laddr(p, dyn[DT_FINI_ARRAY]) + n;
		if (n) DL_DBG(D_FILES, "calling fini_array (%zu): %s", n, p->name);
		while (n--) ((void (*)(void))*--fn)();
	}
#ifndef NO_LEGACY_INITFINI
	if ((dyn[0] & (1 << DT_FINI)) && dyn[DT_FINI]) {
		DL_DBG(D_FILES, "calling fini: %s", p->name);
		fpaddr(p, dyn[DT_FINI])();
	}
#endif
	if (p->map && p->map_len)
		__cxa_finalize_range((uintptr_t)p->map, p->map_len);
}

/* Reference-counted reachability collector for dlclose().
 *
 * Startup objects, RTLD_NODELETE / static-TLS modules, handles with positive
 * direct_opencount, and modules with pending C++ thread_local destructors form
 * the GC root set. Transitive DT_NEEDED and dynamic symbol bindings (sym_deps)
 * are traced from those roots; unreachable runtime DSOs run destructors in
 * reverse dependency order (DF_1_INITFIRST last) before unmapping. */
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
	int wrlock_acquired;

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
	wrlock_acquired = dl_wrlock_enter();

	if (__dl_invalid_handle(h)) {
		dl_wrlock_leave(wrlock_acquired);
		pthread_setcancelstate(cs, 0);
		return -1;
	}
	target = h;
	saved_nsid = target->nsid;
	if (target->unloading && target->direct_opencount == 0 && !target->nodelete) {
		__dl_error("Library handle %p is already being unloaded", h);
		dl_wrlock_leave(wrlock_acquired);
		pthread_setcancelstate(cs, 0);
		return -1;
	}
	if (target->direct_opencount > 0)
		target->direct_opencount--;
	if (target->direct_opencount > 0 || target->nodelete || target->unloading || !target->runtime_loaded)
		goto out_ok;

	ns = &__dl_ns[target->nsid];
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

	my_gen = ++__dl_cur_unload_gen;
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

	int notify_aud = (__dl_nauditors > 0 && saved_nsid >= 0 &&
	                  saved_nsid < DL_NS_MAX && !__dl_ns[saved_nsid].reserved);
	if (notify_aud) {
		dl_wrlock_leave(wrlock_acquired);
		__dl_audit_activity(saved_nsid, LA_ACT_DELETE);
		if (wrlock_acquired) (void)dl_wrlock_enter();
	}

	pthread_mutex_lock(&__dl_init_fini_lock);
	for (i = 0; i < post_cnt; i++) {
		int do_fini = batch[i]->constructed;
		batch[i]->constructed = 0;
		if (!do_fini) continue;
		while (batch[i]->ctor_visitor && batch[i]->ctor_visitor != __pthread_self())
			pthread_cond_wait(&__dl_ctor_cond, &__dl_init_fini_lock);
		batch[i]->ctor_visitor = __pthread_self();
		pthread_mutex_unlock(&__dl_init_fini_lock);
		dl_wrlock_leave(wrlock_acquired);
		dlclose_fini_dso(batch[i]);
		if (wrlock_acquired) (void)dl_wrlock_enter();
		pthread_mutex_lock(&__dl_init_fini_lock);
		batch[i]->ctor_visitor = 0;
		pthread_cond_broadcast(&__dl_ctor_cond);
	}
	for (struct dso **fp = &__dl_fini_head; *fp;) {
		if ((*fp)->unload_gen == my_gen) *fp = (*fp)->fini_next;
		else fp = &(*fp)->fini_next;
	}
	pthread_mutex_unlock(&__dl_init_fini_lock);

	if (notify_aud) {
		for (i = 0; i < post_cnt; i++)
			__dl_audit_objclose_dso(batch[i]);
	}
	closed_batch = 1;

	_r_debug.r_state = RT_DELETE;
	_dl_debug_state();

	for (struct dso **lp = &__dl_lazy_head; *lp;) {
		if ((*lp)->unload_gen == my_gen) *lp = (*lp)->lazy_next;
		else lp = &(*lp)->lazy_next;
	}
	ns = &__dl_ns[saved_nsid];
	for (q = ns->head; q; q = q->next) {
		if (q->unload_gen == my_gen)
			q->in_syms = 0;
	}
	for (q = ns->head; q;) {
		struct dso *qn = q->next;
		if (q->unload_gen == my_gen) {
			if (q == ns->head && saved_nsid >= 0 && saved_nsid < DL_NS_MAX) {
				for (size_t k = 0; k < __dl_nauditors; k++)
					__dl_auditors[k].ns_cookie[saved_nsid] = q->audit_cookie[k];
			}
			if (q->prev) q->prev->next = q->next;
			else ns->head = q->next;
			if (q->next) q->next->prev = q->prev;
			else ns->tail = q->prev;
		}
		q = qn;
	}
	if (!ns->head) ns->active = 0;
	__dl_rebuild_syms(ns);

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
			__dl_release_tls_slot(tid, 0);
		}
		__tl_unlock();
		__restore_sigs(&set);
		for (i = 0; i < post_cnt; i++) {
			if (batch[i]->tls_id > 0 && !batch[i]->static_tls)
				DL_DBG(D_TLS, "reclaimed TLS module %s: modid=%zu",
					batch[i]->name, batch[i]->tls_id);
			free(batch[i]->tls_runtime_buf);
			batch[i]->tls_runtime_buf = 0;
		}
	}

	for (i = 0; i < post_cnt; i++) {
		DL_DBG(D_FILES, "closing file=%s", batch[i]->name);
		__dl_free_dso(batch[i]);
	}
	free(batch);
	__dl_gencnt_subs++;
	_r_debug.r_state = RT_CONSISTENT;
	_dl_debug_state();

out_ok:
	if (wrlock_acquired) {
		dl_wrlock_leave(1);
		if (closed_batch && __dl_nauditors > 0 && saved_nsid >= 0
		    && saved_nsid < DL_NS_MAX && !__dl_ns[saved_nsid].reserved)
			__dl_audit_activity(saved_nsid, LA_ACT_CONSISTENT);
	}
	pthread_setcancelstate(cs, 0);
	return 0;
}
