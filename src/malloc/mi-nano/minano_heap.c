#define _BSD_SOURCE
#include <sys/mman.h>
#include "minano_internal.h"

hidden mi_heap_t *__minano_active_heaps;

static mi_heap_t *g_main_heap_ptr;
static int g_main_heap_active;
static mi_heap_t *g_free_heaps;

static void heap_init_struct(mi_heap_t *h, uintptr_t salt)
{
	memset(h, 0, offsetof(mi_heap_t, mag_slots));
	uint64_t seed = __minano_secret ^ (uintptr_t)h ^ ((uint64_t)salt * MI_SPLITMIX_GAMMA);
	h->rng_state = mi_splitmix64(&seed) | UINT64_C(1);
	h->mag_key = (uintptr_t)mi_splitmix64(&h->rng_state);
	h->secret_copy = __minano_secret;
	__atomic_store_n(&h->fast_seg, MI_FAST_SEG_NONE, __ATOMIC_RELAXED);
}

/* Caller must hold __minano_heaps_lock (Rank 1) */
static mi_heap_t *alloc_heap_struct_locked(uintptr_t salt)
{
	mi_heap_t *h;
	if (g_free_heaps) {
		h = g_free_heaps;
		g_free_heaps = h->next_heap;
	} else {
		size_t alloc_sz = mi_align_up(sizeof(mi_heap_t), MI_OS_PAGE_SIZE);
		void *mem = __mmap(0, alloc_sz, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (mem == MAP_FAILED)
			return 0;
		h = (mi_heap_t *)mem;
	}
	heap_init_struct(h, salt);
	if (!g_main_heap_ptr && !libc.threaded) {
		g_main_heap_ptr = h;
		g_main_heap_active = 1;
	}
	h->prev_heap = 0;
	h->next_heap = __minano_active_heaps;
	if (__minano_active_heaps)
		__minano_active_heaps->prev_heap = h;
	__minano_active_heaps = h;
	return h;
}

hidden __attribute__((__noinline__)) mi_heap_t *__minano_get_or_init_heap(void)
{
	struct pthread *self = __pthread_self();
	if (MI_UNLIKELY(!self))
		return 0;

	mi_heap_t *h = (mi_heap_t *)self->malloc_tls;
	if (h)
		return h;

	mi_heaps_lock();
	mi_seg_lock();
	if (!__minano_init_done) {
		__minano_global_init();
		if (!__minano_init_done) {
			mi_seg_unlock();
			mi_heaps_unlock();
			return 0;
		}
	}
	mi_seg_unlock();

	if (!libc.threaded && g_main_heap_active && g_main_heap_ptr)
		h = g_main_heap_ptr;
	else
		h = alloc_heap_struct_locked((uintptr_t)self);
	if (h)
		self->malloc_tls = h;
	mi_heaps_unlock();
	return h;
}

static void unlink_abandoned_seg_locked(mi_segment_t *seg)
{
	if (seg->prev)
		seg->prev->next = seg->next;
	else
		__minano_abandoned_segs = seg->next;
	if (seg->next)
		seg->next->prev = seg->prev;
	seg->prev = seg->next = 0;
}

/* Caller must hold __minano_seg_lock (Rank 3) */
static mi_segment_t *sweep_abandoned_seg_locked(
	mi_segment_t *seg, int purge_dirty, size_t *trimmed_bytes)
{
	mi_seg_check_cookie(seg);
	for (unsigned s = 1; s < MI_SLICES_PER_SEG; ) {
		if (seg->free_slices & (1U << s)) {
			s++;
			continue;
		}
		mi_page_t *page = &seg->pages[s];
		unsigned k = page->slice_cnt ? page->slice_cnt : 1;
		if (__minano_page_drain_and_can_release(page))
			__minano_segment_release_page_slices(seg, page);
		s += k;
	}
	if (seg->used_slices == 0) {
		unlink_abandoned_seg_locked(seg);
		/* Mark MI_OWNER_FREE before dropping seg_lock so concurrent hints skip `seg` */
		__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
		return seg;
	}
	if (purge_dirty)
		__minano_seg_purge_free_dirty(seg, trimmed_bytes);
	return 0;
}

/*
 * Transfers ownership of non-empty abandoned `seg` to `adopt_heap`.
 * Caller holds `adopt_heap->slice_lock` (Rank 2) and `__minano_seg_lock` (Rank 3).
 * Returns 1 if adopted into `adopt_heap`, or 0 if draining emptied `seg` completely.
 */
static int adopt_abandoned_seg_locked(mi_heap_t *adopt_heap, mi_segment_t *seg)
{
	unlink_abandoned_seg_locked(seg);
	__atomic_store_n(&seg->owner_heap, (uintptr_t)adopt_heap, __ATOMIC_RELEASE);
	seg->abandoned_ops = 0;
	seg->is_warm_empty = 0;
	seg->avail_prev = seg->avail_next = 0;
	seg->avail_bin = 0;

	for (unsigned s = 1; s < MI_SLICES_PER_SEG; ) {
		if (seg->free_slices & (1U << s)) {
			s++;
			continue;
		}
		mi_page_t *p = &seg->pages[s];
		unsigned k = p->slice_cnt ? p->slice_cnt : 1;
		p->xfree_next = 0;
		if (__minano_page_drain_and_can_release(p)) {
			__minano_segment_release_page_slices(seg, p);
		} else if (p->bin < MI_BIN_COUNT) {
			if (p->free || p->bump_cur < p->bump_end) {
				__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
				__atomic_store_n(&p->owner_heap, (uintptr_t)adopt_heap, __ATOMIC_SEQ_CST);
				mi_heap_link_page_front(adopt_heap, p->bin, p);
			} else {
				__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_RELAXED);
				__atomic_store_n(&p->owner_heap, (uintptr_t)adopt_heap, __ATOMIC_SEQ_CST);
				if (MI_UNLIKELY(__atomic_load_n(&p->xfree_summary, __ATOMIC_SEQ_CST) != 0))
					__minano_retire_or_relink_bin_page(adopt_heap, p);
			}
		} else {
			__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_RELAXED);
			__atomic_store_n(&p->owner_heap, (uintptr_t)adopt_heap, __ATOMIC_SEQ_CST);
			if (MI_UNLIKELY(__atomic_load_n(&p->xfree_summary, __ATOMIC_SEQ_CST) != 0)) {
				uint32_t exp = MI_XFREE_FULL;
				if (__atomic_compare_exchange_n(&p->xfree_state, &exp, MI_XFREE_NORMAL,
						0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED) &&
				    __minano_page_drain_and_can_release(p))
					__minano_segment_release_page_slices(seg, p);
			}
		}
		s += k;
	}

	if (seg->used_slices == 0) {
		__minano_heap_avail_remove_locked(adopt_heap, seg);
		__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
		return 0;
	}
	__minano_heap_add_segment_locked(adopt_heap, seg);
	return 1;
}

hidden void __minano_reclaim_abandoned(mi_heap_t *adopt_heap, int purge_dirty, size_t *trimmed_bytes)
{
	if (adopt_heap)
		mi_slice_lock(adopt_heap);
	mi_segment_t *to_free = 0;
	mi_seg_lock();
	mi_segment_t *seg = __minano_abandoned_segs;
	while (seg) {
		mi_segment_t *next_seg = seg->next;
		mi_segment_t *empty_seg = sweep_abandoned_seg_locked(seg, purge_dirty, trimmed_bytes);
		if (empty_seg) {
			empty_seg->next = to_free;
			to_free = empty_seg;
		} else if (adopt_heap) {
			if (adopt_abandoned_seg_locked(adopt_heap, seg))
				break;
			seg->next = to_free;
			to_free = seg;
		}
		seg = next_seg;
	}
	mi_seg_unlock();
	if (adopt_heap)
		mi_slice_unlock(adopt_heap);

	while (to_free) {
		mi_segment_t *nxt = to_free->next;
		to_free->next = 0;
		if (trimmed_bytes && to_free->dirty_slices)
			*trimmed_bytes += (size_t)__builtin_popcount(to_free->dirty_slices) * MI_SLICE_SIZE;
		__minano_release_empty_segment(to_free, 0);
		to_free = nxt;
	}
}

hidden void __minano_reclaim_abandoned_seg_hint(uintptr_t seg_addr)
{
	mi_segment_t *empty_seg = 0;
	mi_seg_lock();
	if (mi_seg_bmap_test(seg_addr)) {
		mi_segment_t *seg = (mi_segment_t *)seg_addr;
		if (__atomic_load_n(&seg->owner_heap, __ATOMIC_RELAXED) == MI_OWNER_ABANDONED)
			empty_seg = sweep_abandoned_seg_locked(seg, 1, 0);
	}
	mi_seg_unlock();
	if (empty_seg)
		__minano_release_empty_segment(empty_seg, 0);
}

static void push_abandoned_seg_locked(mi_segment_t *seg)
{
	seg->prev = 0;
	seg->next = __minano_abandoned_segs;
	if (__minano_abandoned_segs)
		__minano_abandoned_segs->prev = seg;
	__minano_abandoned_segs = seg;
}

static void recycle_heap_struct_locked(mi_heap_t *h)
{
	if (h->prev_heap)
		h->prev_heap->next_heap = h->next_heap;
	else
		__minano_active_heaps = h->next_heap;
	if (h->next_heap)
		h->next_heap->prev_heap = h->prev_heap;
	h->prev_heap = 0;
	if (h == g_main_heap_ptr)
		g_main_heap_active = 0;
	h->next_heap = g_free_heaps;
	g_free_heaps = h;
}

hidden void __malloc_thread_cleanup(void)
{
	struct pthread *self = __pthread_self();
	if (!self)
		return;
	mi_heap_t *h = (mi_heap_t *)self->malloc_tls;
	if (!h)
		return;

	for (int b = 0; b < MI_MAG_BINS; b++) {
		if (h->mag_hdr[b].top)
			__minano_flush_mag_entries(h, b, 0);
	}

	self->malloc_tls = 0;
	__atomic_store_n(&h->fast_seg, MI_FAST_SEG_NONE, __ATOMIC_RELEASE);

	mi_heaps_lock();
	mi_slice_lock(h);
	for (mi_segment_t *sseg = h->seg_head; sseg; sseg = sseg->next) {
		__minano_heap_unmark_warm_seg_locked(sseg);
		for (unsigned s = 1; s < MI_SLICES_PER_SEG; ) {
			if (sseg->free_slices & (1U << s)) {
				s++;
				continue;
			}
			mi_page_t *p = &sseg->pages[s];
			unsigned k = p->slice_cnt ? p->slice_cnt : 1;
			p->prev = p->next = 0;
			p->in_bin = 0;
			__atomic_store_n(&p->owner_heap, MI_OWNER_ABANDONED, __ATOMIC_SEQ_CST);
			if (__minano_page_drain_and_can_release(p)) {
				__minano_segment_release_page_slices(sseg, p);
			} else {
				p->xfree_next = 0;
				__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
			}
			s += k;
		}
	}
	__atomic_store_n(&h->delayed_xfree, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&h->delayed_xfree_spans, 0, __ATOMIC_RELAXED);
	h->cur_seg = 0;
	h->avail_mask = 0;
	memset(h->avail_bins, 0, sizeof(h->avail_bins));

	mi_segment_t *empty_segs = 0;
	mi_seg_lock();
	mi_segment_t *seg = h->seg_head;
	h->seg_head = 0;
	h->seg_count = 0;
	while (seg) {
		mi_segment_t *next_seg = seg->next;
		seg->prev = seg->next = 0;
		seg->avail_prev = seg->avail_next = 0;
		seg->avail_bin = 0;
		if (seg->used_slices == 0) {
			seg->next = empty_segs;
			empty_segs = seg;
		} else {
			__atomic_store_n(&seg->owner_heap, MI_OWNER_ABANDONED, __ATOMIC_RELEASE);
			push_abandoned_seg_locked(seg);
		}
		seg = next_seg;
	}
	recycle_heap_struct_locked(h);
	mi_seg_unlock();
	mi_slice_unlock(h);
	mi_heaps_unlock();

	while (empty_segs) {
		mi_segment_t *nxt = empty_segs->next;
		empty_segs->next = 0;
		__minano_release_empty_segment(empty_segs, 0);
		empty_segs = nxt;
	}
}

/* Caller holds h->slice_lock (Rank 2); detaches empty `seg` or purges its dirty free slices */
static void detach_or_purge_seg_locked(mi_heap_t *h, mi_segment_t *seg,
                                       mi_segment_t **unmap_list, size_t *trimmed_bytes)
{
	if (seg->used_slices == 0) {
		mi_seg_check_cookie(seg);
		__minano_heap_unmark_warm_seg_locked(seg);
		mi_seg_lock();
		__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
		__minano_heap_remove_segment_locked(h, seg);
		mi_seg_bmap_clear((uintptr_t)seg);
		__minano_seg_all_remove(seg);
		mi_seg_unlock();
		seg->next = *unmap_list;
		*unmap_list = seg;
	} else {
		__minano_seg_purge_free_dirty(seg, trimmed_bytes);
	}
}

static void unmap_seg_list(mi_segment_t *list, size_t *trimmed_bytes)
{
	while (list) {
		mi_segment_t *nxt = list->next;
		if (__munmap(list, MI_SEG_SIZE) == 0 && trimmed_bytes)
			*trimmed_bytes += MI_SEG_SIZE;
		list = nxt;
	}
}

hidden void __minano_trim_heap_pages(mi_heap_t *h, size_t *trimmed_bytes)
{
	if (!h)
		return;
	__atomic_store_n(&h->need_trim, 0, __ATOMIC_RELAXED);
	for (int b = 0; b < MI_MAG_BINS; b++) {
		if (h->mag_hdr[b].top)
			__minano_flush_mag_entries(h, b, 0);
	}
	if (__atomic_load_n(&h->delayed_xfree, __ATOMIC_ACQUIRE) != 0)
		__minano_drain_delayed_xfree(h);

	size_t halloc_sz = mi_align_up(sizeof(mi_heap_t), MI_OS_PAGE_SIZE);
	uintptr_t ms0 = mi_align_up((uintptr_t)h->mag_slots, MI_OS_PAGE_SIZE);
	uintptr_t ms1 = (uintptr_t)h + halloc_sz;
	if (ms1 > ms0 && __madvise((void *)ms0, ms1 - ms0, MADV_DONTNEED) == 0 && trimmed_bytes)
		*trimmed_bytes += (ms1 - ms0);

	mi_segment_t *unmap_list = 0;
	mi_slice_lock(h);
	if (__atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0)
		__minano_drain_heap_xfree_spans_locked(h);
	mi_segment_t *seg = h->seg_head;
	while (seg) {
		mi_segment_t *next_seg = seg->next;
		for (unsigned s = 1; s < MI_SLICES_PER_SEG; ) {
			if (seg->free_slices & (1U << s)) {
				s++;
				continue;
			}
			mi_page_t *p = &seg->pages[s];
			unsigned k = p->slice_cnt ? p->slice_cnt : 1;
			if (__minano_page_drain_and_can_release(p)) {
				if (p->bin < MI_BIN_COUNT) {
					__minano_detach_queued_bin_page(h, p);
					mi_heap_unlink_page(h, p->bin, p);
				} else {
					__minano_detach_queued_span_locked(h, p);
				}
				__minano_segment_release_page_slices(seg, p);
			}
			s += k;
		}
		detach_or_purge_seg_locked(h, seg, &unmap_list, trimmed_bytes);
		seg = next_seg;
	}
	mi_slice_unlock(h);

	unmap_seg_list(unmap_list, trimmed_bytes);
}

hidden void __minano_trim_other_heaps(mi_heap_t *caller, size_t *trimmed_bytes)
{
	mi_segment_t *unmap_list = 0;
	mi_heaps_lock();
	for (mi_heap_t *cur = __minano_active_heaps; cur; cur = cur->next_heap) {
		if (cur == caller)
			continue;
		__atomic_store_n(&cur->need_trim, 1, __ATOMIC_RELEASE);
		mi_slice_lock(cur);
		if (__atomic_load_n(&cur->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0)
			__minano_drain_heap_xfree_spans_locked(cur);
		mi_segment_t *seg = cur->seg_head;
		while (seg) {
			mi_segment_t *next_seg = seg->next;
			for (unsigned s = 1; s < MI_SLICES_PER_SEG; ) {
				if (seg->free_slices & (1U << s)) {
					s++;
					continue;
				}
				mi_page_t *p = &seg->pages[s];
				unsigned k = p->slice_cnt ? p->slice_cnt : 1;
				if (p->bin == MI_BIN_LARGE_SPAN &&
				    __atomic_load_n(&p->xfree_summary, __ATOMIC_RELAXED) != 0 &&
				    __minano_page_drain_and_can_release(p)) {
					__minano_detach_queued_span_locked(cur, p);
					__minano_segment_release_page_slices(seg, p);
				}
				s += k;
			}
			detach_or_purge_seg_locked(cur, seg, &unmap_list, trimmed_bytes);
			seg = next_seg;
		}
		mi_slice_unlock(cur);
	}
	mi_heaps_unlock();

	unmap_seg_list(unmap_list, trimmed_bytes);
}

hidden void __minano_trim_free_heaps(size_t *trimmed_bytes)
{
	size_t alloc_sz = mi_align_up(sizeof(mi_heap_t), MI_OS_PAGE_SIZE);
	for (;;) {
		mi_heap_t *batch[MI_TRIM_BATCH_SIZE];
		size_t n = 0;
		mi_heaps_lock();
		mi_heap_t *keep = 0;
		while (g_free_heaps && n < MI_TRIM_BATCH_SIZE) {
			mi_heap_t *h = g_free_heaps;
			g_free_heaps = h->next_heap;
			if (h == g_main_heap_ptr) {
				if (g_main_heap_active) {
					keep = h;
				} else {
					g_main_heap_ptr = 0;
					batch[n++] = h;
				}
			} else {
				batch[n++] = h;
			}
		}
		if (keep) {
			keep->next_heap = g_free_heaps;
			g_free_heaps = keep;
		}
		mi_heaps_unlock();
		if (!n)
			break;
		for (size_t i = 0; i < n; i++) {
			if (__munmap(batch[i], alloc_sz) == 0 && trimmed_bytes)
				*trimmed_bytes += alloc_sz;
		}
	}
}

/*
 * Post-fork child recovery helpers (single-threaded child context):
 *   1. Salvage free slots stranded in vanished threads' TLS magazines into
 *      each target page's out-of-band `xfree_bmap`.
 *   2. Rebuild the surviving caller thread's `avail_bins` & retired page states.
 *   3. Transition vanished threads' segments to `__minano_abandoned_segs` (or
 *      release them immediately if all pages drained empty).
 */
static void fork_salvage_vanished_heap(mi_heap_t *cur)
{
	if (!__minano_seg_bmap)
		return;
	uintptr_t mkey = cur->mag_key;
	uint64_t secret = __minano_secret;
	for (int b = 0; b < MI_MAG_BINS; b++) {
		uint32_t top = cur->mag_hdr[b].top;
		if (top > MI_MAG_SLOTS)
			top = MI_MAG_SLOTS;
		for (uint32_t ti = 0; ti < top; ti++) {
			uintptr_t pa = cur->mag_slots[b][ti] ^ mkey;
			if ((pa & MI_ALIGN_MASK) != 0 || !mi_seg_bmap_test(pa))
				continue;
			mi_segment_t *seg = (mi_segment_t *)(pa & MI_SEG_MASK);
			size_t slice_idx = (pa & MI_SEG_OFFSET_MASK) >> MI_SLICE_SHIFT;
			if (slice_idx == 0 || (seg->free_slices & (1U << slice_idx)))
				continue;
			mi_page_t *page = &seg->pages[slice_idx];
			if (page->lead_offset >= slice_idx)
				continue;
			page -= page->lead_offset;
			if (!page->capacity || (pa - page->data_start) >= page->data_len)
				continue;
			uint64_t idx = mi_rotr64(pa - page->data_start, page->shift) * page->inv64_odd;
			if (idx >= page->capacity)
				continue;
			if (*mi_slot_tag_cptr((const void *)pa) != mi_free_tag(pa, secret))
				continue;
			uint32_t w = (uint32_t)(idx >> MI_BMAP_SHIFT);
			mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);
			if ((page->owner_bmap[w] & bit) && !(page->xfree_bmap[w] & bit)) {
				page->xfree_bmap[w] |= bit;
				page->xfree_summary |= (MI_BMAP_ONE << (w >> MI_SUM_GROUP_SHIFT));
			}
		}
	}
}

static void atfork_reset_locks_and_inflight(void)
{
	__minano_huge_lock[0] = 0;
	__minano_seg_lock[0] = 0;
	__minano_heaps_lock[0] = 0;
	for (mi_heap_t *h = __minano_active_heaps; h; h = h->next_heap)
		h->slice_lock[0] = 0;

	for (mi_segment_t *aseg = __minano_all_segs; aseg; aseg = aseg->all_next) {
		for (unsigned s = 1; s < MI_SLICES_PER_SEG; ) {
			if (aseg->free_slices & (1U << s)) {
				s++;
				continue;
			}
			mi_page_t *ap = &aseg->pages[s];
			unsigned k = ap->slice_cnt ? ap->slice_cnt : 1;
			__atomic_store_n(&ap->xfree_inflight, 0, __ATOMIC_RELAXED);
			s += k;
		}
	}
}

static size_t atfork_rebuild_caller_heap(mi_heap_t *self_h)
{
	size_t kept_warm = 0;
	self_h->prev_heap = 0;
	self_h->next_heap = 0;
	__minano_active_heaps = self_h;

	for (mi_segment_t *s = self_h->seg_head; s; s = s->next) {
		s->avail_prev = s->avail_next = 0;
		s->avail_bin = 0;
		for (unsigned sl = 1; sl < MI_SLICES_PER_SEG; ) {
			if (s->free_slices & (1U << sl)) {
				sl++;
				continue;
			}
			mi_page_t *p = &s->pages[sl];
			unsigned k = p->slice_cnt ? p->slice_cnt : 1;
			p->xfree_next = 0;
			__minano_page_collect_xthread(p);
			if (p->bin == MI_BIN_LARGE_SPAN) {
				if (__atomic_load_n(&p->used, __ATOMIC_RELAXED) == 0) {
					__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
					__minano_segment_release_page_slices(s, p);
				} else {
					__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_RELAXED);
				}
			} else if (p->in_bin) {
				__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
			} else if (__atomic_load_n(&p->used, __ATOMIC_RELAXED) == 0) {
				__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
				__minano_segment_release_page_slices(s, p);
			} else if (p->free || p->bump_cur < p->bump_end) {
				__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
				mi_heap_link_page_front(self_h, p->bin, p);
			} else {
				__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_RELAXED);
			}
			sl += k;
		}
		__minano_heap_avail_sync_locked(self_h, s);
		if (s->is_warm_empty)
			kept_warm++;
	}
	return kept_warm;
}

static void atfork_abandon_vanished_heap(mi_heap_t *cur, mi_segment_t **empty_segs)
{
	mi_segment_t *seg = cur->seg_head;
	cur->seg_head = 0;
	cur->seg_count = 0;
	while (seg) {
		mi_segment_t *next_seg = seg->next;
		seg->is_warm_empty = 0;
		seg->avail_prev = seg->avail_next = 0;
		seg->avail_bin = 0;
		__atomic_store_n(&seg->owner_heap, MI_OWNER_ABANDONED, __ATOMIC_RELAXED);
		for (unsigned s = 1; s < MI_SLICES_PER_SEG; ) {
			if (seg->free_slices & (1U << s)) {
				s++;
				continue;
			}
			mi_page_t *p = &seg->pages[s];
			unsigned k = p->slice_cnt ? p->slice_cnt : 1;
			p->prev = p->next = 0;
			p->xfree_next = 0;
			p->in_bin = 0;
			__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
			__atomic_store_n(&p->owner_heap, MI_OWNER_ABANDONED, __ATOMIC_RELAXED);
			__minano_page_collect_xthread(p);
			if (__atomic_load_n(&p->used, __ATOMIC_RELAXED) == 0)
				__minano_segment_release_page_slices(seg, p);
			s += k;
		}
		if (seg->used_slices == 0) {
			__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELAXED);
			seg->prev = 0;
			seg->next = *empty_segs;
			*empty_segs = seg;
		} else {
			push_abandoned_seg_locked(seg);
		}
		seg = next_seg;
	}
	if (cur == g_main_heap_ptr)
		g_main_heap_active = 0;
	cur->prev_heap = 0;
	cur->next_heap = g_free_heaps;
	g_free_heaps = cur;
}

void __malloc_atfork(int who)
{
	if (who < 0) {
		mi_heaps_lock();
		for (mi_heap_t *h = __minano_active_heaps; h; h = h->next_heap)
			mi_slice_lock(h);
		mi_seg_lock();
		mi_huge_lock();
		return;
	}
	if (who == 0) {
		mi_huge_unlock();
		mi_seg_unlock();
		for (mi_heap_t *h = __minano_active_heaps; h; h = h->next_heap)
			mi_slice_unlock(h);
		mi_heaps_unlock();
		return;
	}

	atfork_reset_locks_and_inflight();

	struct pthread *self = __pthread_self();
	mi_heap_t *self_h = self ? (mi_heap_t *)self->malloc_tls : 0;

	for (mi_heap_t *h = __minano_active_heaps; h; h = h->next_heap) {
		if (h != self_h)
			fork_salvage_vanished_heap(h);
	}

	mi_segment_t *empty_segs = 0;
	mi_heap_t *cur = __minano_active_heaps;
	__minano_active_heaps = 0;

	size_t kept_warm = 0;
	while (cur) {
		mi_heap_t *next_h = cur->next_heap;
		__atomic_store_n(&cur->delayed_xfree, 0, __ATOMIC_RELAXED);
		__atomic_store_n(&cur->delayed_xfree_spans, 0, __ATOMIC_RELAXED);
		cur->cur_seg = (cur == self_h) ? cur->seg_head : 0;
		cur->avail_mask = 0;
		memset(cur->avail_bins, 0, sizeof(cur->avail_bins));
		if (cur == self_h)
			kept_warm = atfork_rebuild_caller_heap(cur);
		else
			atfork_abandon_vanished_heap(cur, &empty_segs);
		cur = next_h;
	}
	__atomic_store_n(&__minano_heap_warm_segs, kept_warm, __ATOMIC_RELAXED);

	while (empty_segs) {
		mi_segment_t *nxt = empty_segs->next;
		empty_segs->next = 0;
		__minano_release_empty_segment(empty_segs, 0);
		empty_segs = nxt;
	}
}
