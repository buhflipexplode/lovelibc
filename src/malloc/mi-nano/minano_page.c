#define _BSD_SOURCE
#include "minano_internal.h"

static void __minano_free_owner_empty_page(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page);

/* Power-of-two factor shift s where stride == odd << s (odd in {1,3,5,7,9,11,13,15}) */
static const uint8_t bin_shifts[MI_BIN_COUNT] = {
	4,  5,  4,  6,  4,  5,  4,  7,
	4,  5,  4,  6,  4,  5,  4,  8,
	5,  6,  5,  7,  5,  6,  5,  9,
	6,  7,  6,  8,  6,  7,  6,  10,
	7,  8,  7,  9,  7,  8,  7,  11,
	8,  9,  8,  10, 8,  9,  8,  12,
	9,  10, 9,  11, 9,  10, 9,  13,
	10, 11, 10, 12, 10, 11, 10, 14,
	11, 12, 11, 13, 11, 12, 11, 15,
	12, 13, 12, 14, 12, 13, 12, 16
};

/* Number of 64 KiB slices backing each bin page (1, 2, or 4 slices) */
static const uint8_t bin_slice_cnt[MI_BIN_COUNT] = {
	1, 1, 1, 1, 1, 1, 1, 1,  1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1,  1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1,  1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1,  2, 2, 2, 2, 2, 2, 2, 2,
	4, 4, 4, 4, 4, 4, 4, 4,  4, 4, 4, 4, 4, 4, 4, 4
};

static const uint64_t odd_inv_tab[16] = {
	0, MI_INV64_1,  0, MI_INV64_3,  0, MI_INV64_5,  0, MI_INV64_7,
	0, MI_INV64_9,  0, MI_INV64_11, 0, MI_INV64_13, 0, MI_INV64_15
};

static uint32_t g_abandoned_free_ops;

hidden void __minano_segment_release_page_slices(mi_segment_t *seg, mi_page_t *page)
{
	size_t s = (size_t)(page - seg->pages);
	unsigned k = page->slice_cnt;
	uint32_t mask = mi_slice_range_mask((unsigned)s, k);

	seg->free_slices |= mask;
	seg->used_slices -= k;
	uintptr_t oh = __atomic_load_n(&seg->owner_heap, __ATOMIC_RELAXED);
	if (oh > MI_OWNER_ABANDONED)
		__minano_heap_avail_sync_locked((mi_heap_t *)oh, seg);
	__atomic_signal_fence(__ATOMIC_RELEASE);

	__atomic_store_n(&page->capacity, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&page->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
	__atomic_store_n(&page->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
	page->xfree_next = 0;
	for (unsigned j = 1; j < k; j++)
		__atomic_store_n(&seg->pages[s + j].lead_offset, 0, __ATOMIC_RELAXED);
	page->free = 0;
	page->bump_cur = page->bump_end = 0;
	__atomic_store_n(&page->slice_cnt, 0, __ATOMIC_RELAXED);
}

/*
 * Drains wait-free remote frees recorded in `page->xfree_bmap` into `page->free`
 * without chasing user payload pointers from foreign threads. For single-object
 * large spans, payload freelist writes are skipped so untouched zero pages stay
 * clean until the slices are recycled or purged.
 */
hidden __attribute__((__noinline__)) uint32_t __minano_page_collect_xthread(mi_page_t *page)
{
	mi_bmap_t sum = __atomic_exchange_n(&page->xfree_summary, 0, __ATOMIC_ACQUIRE);
	if (!sum)
		return 0;

	uint32_t cnt = 0;
	uintptr_t dstart = page->data_start;
	size_t stride = page->stride;
	uint64_t lkey = page->xor_key;
	uint64_t secret = __minano_secret;
	mi_bmap_t *obmap = page->owner_bmap;
	mi_bmap_t *xbmap = page->xfree_bmap;
	void *new_head = page->free;
	int is_large = (page->bin == MI_BIN_LARGE_SPAN);
	uint32_t cap = page->capacity;

	while (sum) {
		unsigned sbit = mi_ctz_bmap(sum);
		sum &= sum - MI_BMAP_ONE;
		for (unsigned g = 0; g < MI_SUM_GROUP_WORDS; g++) {
			unsigned w = (sbit << MI_SUM_GROUP_SHIFT) + g;
			if ((is_large && g > 0) || (!is_large && ((uint32_t)w << MI_BMAP_SHIFT) >= cap))
				break;
			mi_bmap_t m = __atomic_exchange_n(&xbmap[w], 0, __ATOMIC_ACQUIRE);
			if (!m)
				continue;
			if (MI_UNLIKELY((obmap[w] & m) != m))
				a_crash();
			obmap[w] &= ~m;
			if (MI_UNLIKELY(is_large)) {
				cnt += mi_popcnt_bmap(m);
				continue;
			}
			uint32_t base_idx = w << MI_BMAP_SHIFT;
			while (m) {
				unsigned bit_i = mi_ctz_bmap(m);
				m &= m - MI_BMAP_ONE;
				uint32_t idx = base_idx + bit_i;
				uintptr_t cur = dstart + (size_t)idx * stride;
				*(uint64_t *)cur = mi_enc_slot((uintptr_t)new_head, idx, (const void *)cur, lkey);
				*mi_slot_tag_ptr((void *)cur) = mi_free_tag(cur, secret);
				new_head = (void *)cur;
				cnt++;
			}
		}
	}

	page->free = new_head;
	uint32_t prev_used = __atomic_load_n(&page->used, __ATOMIC_RELAXED);
	if (MI_UNLIKELY(cnt > prev_used))
		a_crash();
	__atomic_store_n(&page->used, prev_used - cnt, __ATOMIC_RELAXED);
	return cnt;
}

/*
 * Returns 1 iff `page` has zero live slots AND zero in-flight remote-free
 * producers (`xfree_inflight == 0`), guaranteeing no thread can touch `page`
 * or its backing segment after the caller reclaims its slices.
 */
hidden int __minano_page_drain_and_can_release(mi_page_t *page)
{
	for (;;) {
		__minano_page_collect_xthread(page);
		if (__atomic_load_n(&page->used, __ATOMIC_RELAXED) != 0)
			return 0;
		if (__atomic_load_n(&page->xfree_inflight, __ATOMIC_ACQUIRE) == 0) {
			if (__atomic_load_n(&page->xfree_summary, __ATOMIC_ACQUIRE) == 0)
				return 1;
			continue;
		}
		a_spin();
	}
}

hidden void __minano_retire_or_relink_bin_page(mi_heap_t *h, mi_page_t *p)
{
	if (p->free || p->bump_cur < p->bump_end) {
		mi_heap_link_page_front(h, p->bin, p);
		return;
	}
	__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_SEQ_CST);
	if (MI_UNLIKELY(__atomic_load_n(&p->xfree_summary, __ATOMIC_SEQ_CST) != 0)) {
		uint32_t exp = MI_XFREE_FULL;
		if (__atomic_compare_exchange_n(&p->xfree_state, &exp, MI_XFREE_NORMAL,
				0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
			__minano_page_collect_xthread(p);
			if (p->free)
				mi_heap_link_page_front(h, p->bin, p);
			else
				__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_SEQ_CST);
		}
	}
}

hidden void __minano_detach_queued_bin_page(mi_heap_t *h, mi_page_t *target)
{
	if (__atomic_load_n(&target->xfree_state, __ATOMIC_ACQUIRE) != MI_XFREE_QUEUED)
		return;
	mi_page_t *list = __atomic_exchange_n(&h->delayed_xfree, 0, __ATOMIC_ACQUIRE);
	while (list) {
		mi_page_t *p = list;
		list = p->xfree_next;
		p->xfree_next = 0;
		__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_SEQ_CST);
		if (p == target)
			continue;
		__minano_page_collect_xthread(p);
		__minano_retire_or_relink_bin_page(h, p);
	}
}

hidden void __minano_drain_delayed_xfree(mi_heap_t *h)
{
	mi_page_t *list = __atomic_exchange_n(&h->delayed_xfree, 0, __ATOMIC_ACQUIRE);
	while (list) {
		mi_page_t *p = list;
		list = p->xfree_next;
		p->xfree_next = 0;
		__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_SEQ_CST);
		__minano_page_collect_xthread(p);
		if (MI_UNLIKELY(__atomic_load_n(&p->used, __ATOMIC_RELAXED) == 0)) {
			mi_segment_t *seg = (mi_segment_t *)((uintptr_t)p & MI_SEG_MASK);
			mi_heap_link_page_front(h, p->bin, p);
			__minano_free_owner_empty_page(h, seg, p);
		} else {
			__minano_retire_or_relink_bin_page(h, p);
		}
	}
}

/* Caller must hold h->slice_lock (Rank 2) */
hidden int __minano_drain_heap_xfree_spans_locked(mi_heap_t *h)
{
	mi_page_t *list = __atomic_exchange_n(&h->delayed_xfree_spans, 0, __ATOMIC_ACQUIRE);
	if (!list)
		return 0;
	int released = 0;
	while (list) {
		mi_page_t *p = list;
		list = p->xfree_next;
		p->xfree_next = 0;
		__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_SEQ_CST);
		if (__minano_page_drain_and_can_release(p)) {
			mi_segment_t *seg = (mi_segment_t *)((uintptr_t)p & MI_SEG_MASK);
			__minano_segment_release_page_slices(seg, p);
			released = 1;
		}
	}
	return released;
}

/* Caller must hold h->slice_lock (Rank 2) */
hidden void __minano_detach_queued_span_locked(mi_heap_t *h, mi_page_t *target)
{
	if (__atomic_load_n(&target->xfree_state, __ATOMIC_ACQUIRE) != MI_XFREE_QUEUED)
		return;
	mi_page_t *list = __atomic_exchange_n(&h->delayed_xfree_spans, 0, __ATOMIC_ACQUIRE);
	while (list) {
		mi_page_t *p = list;
		list = p->xfree_next;
		p->xfree_next = 0;
		__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_SEQ_CST);
		if (p == target)
			continue;
		if (__minano_page_drain_and_can_release(p)) {
			mi_segment_t *seg = (mi_segment_t *)((uintptr_t)p & MI_SEG_MASK);
			__minano_segment_release_page_slices(seg, p);
		}
	}
}

/*
 * Publishes a cross-thread free into `page->xfree_bmap` under `xfree_inflight`
 * lifetime protection and Dekker SEQ_CST ordering against the owner thread:
 *   - Pinning `xfree_inflight` with SEQ_CST before re-checking `owner_bmap` and
 *     the +8 canary tag ensures any concurrent local free either already wrote
 *     its canary/cleared `owner_bmap` (trapping here) or will spin in
 *     `mi_check_no_concurrent_xfree` until our `xfree_bmap` bit is visible.
 *   - If `page` was retired (`MI_XFREE_FULL`), transitions it to `MI_XFREE_QUEUED`
 *     and pushes it onto the owner heap's lock-free MPSC stack.
 */
hidden void __minano_xfree_publish_slot(mi_page_t *page, void *p, uint32_t word_idx, mi_bmap_t bit)
{
	uintptr_t seg_addr = (uintptr_t)page & MI_SEG_MASK;
	__atomic_add_fetch(&page->xfree_inflight, 1, __ATOMIC_SEQ_CST);
	__atomic_thread_fence(__ATOMIC_SEQ_CST);

	if (MI_UNLIKELY(!(__atomic_load_n(&page->owner_bmap[word_idx], __ATOMIC_ACQUIRE) & bit)))
		a_crash();
	if (MI_UNLIKELY(__atomic_load_n(mi_slot_tag_cptr(p), __ATOMIC_ACQUIRE) ==
	                mi_free_tag((uintptr_t)p, __minano_secret)))
		a_crash();

	int pb = __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED);
	if (MI_UNLIKELY(pb != 0)) {
		memset(p, (unsigned char)pb, page->stride);
		*mi_slot_tag_ptr(p) = 0;
	}

	mi_bmap_t prev = __atomic_fetch_or(&page->xfree_bmap[word_idx], bit, __ATOMIC_SEQ_CST);
	if (MI_UNLIKELY((prev & bit) != 0))
		a_crash();

	__atomic_fetch_or(&page->xfree_summary,
		MI_BMAP_ONE << (word_idx >> MI_SUM_GROUP_SHIFT), __ATOMIC_SEQ_CST);

	uintptr_t oh = __atomic_load_n(&page->owner_heap, __ATOMIC_SEQ_CST);
	int was_abandoned = (oh == MI_OWNER_ABANDONED);
	int need_hint = 0;

	if (MI_LIKELY(oh > MI_OWNER_ABANDONED)) {
		if (__atomic_load_n(&page->xfree_state, __ATOMIC_SEQ_CST) == MI_XFREE_FULL) {
			uint32_t exp = MI_XFREE_FULL;
			if (__atomic_compare_exchange_n(&page->xfree_state, &exp, MI_XFREE_QUEUED,
					0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
				mi_heap_t *oh_ptr = (mi_heap_t *)oh;
				mi_page_t **qhead = (page->bin == MI_BIN_LARGE_SPAN)
					? &oh_ptr->delayed_xfree_spans
					: &oh_ptr->delayed_xfree;
				mi_page_t *old_head = __atomic_load_n(qhead, __ATOMIC_RELAXED);
				do {
					page->xfree_next = old_head;
				} while (!__atomic_compare_exchange_n(qhead, &old_head, page,
					1, __ATOMIC_RELEASE, __ATOMIC_RELAXED));
			}
		}
	} else if (MI_UNLIKELY(was_abandoned)) {
		if (page->bin == MI_BIN_LARGE_SPAN) {
			need_hint = 1;
		} else {
			mi_segment_t *seg = (mi_segment_t *)seg_addr;
			uint32_t aops = __atomic_add_fetch(&seg->abandoned_ops, 1U, __ATOMIC_RELAXED);
			if (aops >= MI_ABANDONED_SEG_OPS_MAX ||
			    aops >= __atomic_load_n(&page->used, __ATOMIC_RELAXED)) {
				__atomic_store_n(&seg->abandoned_ops, 0, __ATOMIC_RELAXED);
				need_hint = 1;
			}
		}
	}

	__atomic_sub_fetch(&page->xfree_inflight, 1, __ATOMIC_RELEASE);

	if (MI_UNLIKELY(need_hint)) {
		__minano_reclaim_abandoned_seg_hint(seg_addr);
	} else if (MI_UNLIKELY(was_abandoned)) {
		uint32_t ops = __atomic_fetch_add(&g_abandoned_free_ops, 1U, __ATOMIC_RELAXED) + 1U;
		if (ops >= MI_ABANDONED_GLOB_OPS_MAX) {
			__atomic_store_n(&g_abandoned_free_ops, 0, __ATOMIC_RELAXED);
			__minano_reclaim_abandoned(0, 1, 0);
		}
	}
}

static void __minano_free_owner_empty_page(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page)
{
	int bin = page->bin;
	/* Keep the sole active page in `bin` warm to avoid ping-pong slice churn */
	if (h->pages[bin] == page && !page->next)
		return;
	mi_slice_lock(h);
	if (!__minano_page_drain_and_can_release(page)) {
		mi_slice_unlock(h);
		return;
	}
	__minano_detach_queued_bin_page(h, page);
	mi_heap_unlink_page(h, bin, page);
	__minano_segment_release_page_slices(seg, page);
	mi_segment_t *rel_seg = __minano_detach_excess_empty_seg_locked(h, seg);
	mi_slice_unlock(h);
	if (rel_seg)
		__minano_release_empty_segment(rel_seg, 1);
}

static void free_local_large_span(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page,
                                  uint32_t w, mi_bmap_t bit)
{
	mi_slice_lock(h);
	if (MI_UNLIKELY(!(page->owner_bmap[w] & bit)))
		a_crash();
	__atomic_store_n(&page->owner_bmap[w], page->owner_bmap[w] & ~bit, __ATOMIC_RELEASE);
	if (libc.threaded)
		__atomic_thread_fence(__ATOMIC_SEQ_CST);
	mi_check_no_concurrent_xfree(page, w, bit);
	__atomic_store_n(&page->used, 0U, __ATOMIC_RELAXED);

	mi_segment_t *rel_seg = 0;
	if (__minano_page_drain_and_can_release(page)) {
		__minano_detach_queued_span_locked(h, page);
		__minano_segment_release_page_slices(seg, page);
		rel_seg = __minano_detach_excess_empty_seg_locked(h, seg);
	}
	mi_slice_unlock(h);
	if (rel_seg)
		__minano_release_empty_segment(rel_seg, 1);
}

hidden void __minano_return_slot_to_page(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page,
                                         void *p, uint32_t idx, int already_tagged)
{
	uintptr_t owner = __atomic_load_n(&page->owner_heap, __ATOMIC_ACQUIRE);
	if (MI_UNLIKELY(owner == MI_OWNER_FREE))
		a_crash();

	uint32_t w = idx >> MI_BMAP_SHIFT;
	mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);

	if (!h || (uintptr_t)h != owner) {
		__minano_xfree_publish_slot(page, p, w, bit);
		return;
	}

	if (MI_UNLIKELY(page->bin == MI_BIN_LARGE_SPAN)) {
		free_local_large_span(h, seg, page, w, bit);
		return;
	}

	if (MI_UNLIKELY(!(page->owner_bmap[w] & bit)))
		a_crash();
	__atomic_store_n(&page->owner_bmap[w], page->owner_bmap[w] & ~bit, __ATOMIC_RELEASE);
	if (!already_tagged) {
		if (libc.threaded)
			__atomic_thread_fence(__ATOMIC_SEQ_CST);
		mi_check_no_concurrent_xfree(page, w, bit);
	} else if (MI_UNLIKELY(__atomic_load_n(&page->xfree_bmap[w], __ATOMIC_ACQUIRE) & bit)) {
		a_crash();
	}

	int was_empty_free = (page->free == 0);
	*(uint64_t *)p = mi_enc_slot((uintptr_t)page->free, idx, p, page->xor_key);
	if (!already_tagged)
		*mi_slot_tag_ptr(p) = mi_free_tag((uintptr_t)p, h->secret_copy);
	page->free = p;

	uint32_t rem_used = __atomic_load_n(&page->used, __ATOMIC_RELAXED) - 1U;
	__atomic_store_n(&page->used, rem_used, __ATOMIC_RELAXED);
	if (page == h->pages[page->bin])
		return;

	if (rem_used > 0 && __atomic_load_n(&page->xfree_summary, __ATOMIC_RELAXED) != 0)
		__minano_page_collect_xthread(page);
	if (MI_UNLIKELY(__atomic_load_n(&page->used, __ATOMIC_RELAXED) == 0)) {
		if (!page->in_bin) {
			uint32_t exp = MI_XFREE_FULL;
			if (__atomic_compare_exchange_n(&page->xfree_state, &exp, MI_XFREE_NORMAL,
					0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED))
				mi_heap_link_page_front(h, page->bin, page);
		}
		__minano_free_owner_empty_page(h, seg, page);
		return;
	}

	if (page->in_bin) {
		if (was_empty_free) {
			int bin = page->bin;
			mi_heap_unlink_page(h, bin, page);
			mi_heap_link_page_front(h, bin, page);
		}
	} else {
		uint32_t exp = MI_XFREE_FULL;
		if (__atomic_compare_exchange_n(&page->xfree_state, &exp, MI_XFREE_NORMAL,
				0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED))
			mi_heap_link_page_front(h, page->bin, page);
	}
}

hidden __attribute__((__noinline__)) mi_page_t *__minano_alloc_fresh_page(mi_heap_t *h, int bin)
{
	unsigned k = bin_slice_cnt[bin];
	int s = -1;
	mi_page_t *adopted = 0;

	mi_segment_t *seg = __minano_acquire_seg_slices_locked(h, k, bin, &s, &adopted);
	if (adopted)
		return adopted;
	if (!seg)
		return 0;

	uint32_t mask = mi_slice_range_mask((unsigned)s, k);
	int fresh_zero = ((seg->dirty_slices & mask) == 0);

	size_t stride = __minano_bin_strides[bin];
	unsigned shift = bin_shifts[bin];
	size_t odd = stride >> shift;
	size_t span_bytes = (size_t)k << MI_SLICE_SHIFT;
	uint32_t cap = (uint32_t)(span_bytes / stride);
	uintptr_t dstart = (uintptr_t)seg + ((size_t)s << MI_SLICE_SHIFT);

	mi_page_t *page = &seg->pages[s];
	memset(page, 0, sizeof(*page));
	page->bump_cur = dstart;
	page->bump_end = dstart + (size_t)cap * stride;
	page->xor_key = mi_splitmix64(&h->rng_state) | UINT64_C(1);
	page->owner_bmap = mi_seg_owner_bmap(seg, (size_t)s);
	page->xfree_bmap = mi_seg_xfree_bmap(seg, (size_t)s);
	size_t bmap_words = (cap + MI_BMAP_MASK) >> MI_BMAP_SHIFT;
	memset(page->owner_bmap, 0, bmap_words * sizeof(mi_bmap_t));
	memset(page->xfree_bmap, 0, bmap_words * sizeof(mi_bmap_t));
	page->is_zero = (uint8_t)fresh_zero;

	page->data_start = dstart;
	page->data_len = (size_t)cap * stride;
	page->stride = stride;
	page->inv64_odd = odd_inv_tab[odd];
	page->shift = (uint8_t)shift;
	page->bin = (uint8_t)bin;
	__atomic_store_n(&page->slice_cnt, (uint8_t)k, __ATOMIC_RELAXED);
	page->lead_offset = 0;

	for (unsigned j = 1; j < k; j++)
		__atomic_store_n(&seg->pages[s + j].lead_offset, (uint8_t)j, __ATOMIC_RELAXED);
	__atomic_store_n(&page->owner_heap, (uintptr_t)h, __ATOMIC_RELEASE);
	__atomic_store_n(&page->capacity, cap, __ATOMIC_RELEASE);

	__atomic_signal_fence(__ATOMIC_RELEASE);
	__minano_heap_unmark_warm_seg_locked(seg);
	seg->dirty_slices |= mask;
	seg->used_slices += k;
	seg->free_slices &= ~mask;
	__minano_heap_avail_sync_locked(h, seg);
	mi_slice_unlock(h);

	mi_heap_link_page_front(h, bin, page);
	return page;
}

static void clear_dirty_span(unsigned char *base, size_t req_n,
                             uint32_t old_dirty, unsigned s, unsigned k)
{
	for (unsigned j = 0; j < k; j++) {
		size_t off = (size_t)j << MI_SLICE_SHIFT;
		if (off >= req_n)
			break;
		if (!(old_dirty & (1U << (s + j))))
			continue;
		size_t chunk = req_n - off;
		if (chunk > MI_SLICE_SIZE)
			chunk = MI_SLICE_SIZE;
		mi_clear_dirty_pages(base + off, chunk);
	}
}

hidden __attribute__((__noinline__)) void *__minano_alloc_large_span(
	mi_heap_t *h, size_t req_n, int zero_req)
{
	if (!h) {
		h = __minano_get_or_init_heap();
		if (MI_UNLIKELY(!h))
			return __minano_alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);
	}
	if (MI_UNLIKELY(__atomic_load_n(&h->need_trim, __ATOMIC_RELAXED) != 0)) {
		__atomic_store_n(&h->need_trim, 0, __ATOMIC_RELAXED);
		__minano_trim_heap_pages(h, 0);
	}

	size_t eff_n = req_n ? req_n : 1UL;
	unsigned k = (unsigned)((eff_n + MI_SLICE_SIZE - 1UL) >> MI_SLICE_SHIFT);
	if (k > MI_MAX_SPAN_SLICES)
		return __minano_alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);

	int s = -1;
	mi_segment_t *seg = __minano_acquire_seg_slices_locked(h, k, -1, &s, 0);
	if (!seg)
		return __minano_alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);

	uint32_t mask = mi_slice_range_mask((unsigned)s, k);
	uint32_t old_dirty = seg->dirty_slices & mask;
	int fresh_zero = (old_dirty == 0);

	size_t span_bytes = (size_t)k << MI_SLICE_SHIFT;
	uintptr_t dstart = (uintptr_t)seg + ((size_t)s << MI_SLICE_SHIFT);

	mi_page_t *page = &seg->pages[s];
	page->free = 0;
	page->bump_cur = dstart + span_bytes;
	page->bump_end = dstart + span_bytes;
	page->xor_key = 0;
	page->next = 0;
	page->prev = 0;
	__atomic_store_n(&page->used, 1U, __ATOMIC_RELAXED);
	page->bump_idx = 1;
	page->is_zero = (uint8_t)fresh_zero;
	page->in_bin = 0;

	page->data_start = dstart;
	__atomic_store_n(&page->data_len, span_bytes, __ATOMIC_RELAXED);
	__atomic_store_n(&page->stride, span_bytes, __ATOMIC_RELAXED);
	page->inv64_odd = MI_INV64_1;
	page->owner_bmap = mi_seg_owner_bmap(seg, (size_t)s);
	page->xfree_bmap = mi_seg_xfree_bmap(seg, (size_t)s);
	page->owner_bmap[0] = MI_BMAP_ONE;
	page->xfree_bmap[0] = 0;
	__atomic_store_n(&page->xfree_summary, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&page->xfree_inflight, 0, __ATOMIC_RELAXED);
	page->xfree_next = 0;
	__atomic_store_n(&page->xfree_state, MI_XFREE_FULL, __ATOMIC_RELAXED);
	page->shift = MI_SLICE_SHIFT;
	page->bin = MI_BIN_LARGE_SPAN;
	__atomic_store_n(&page->slice_cnt, (uint8_t)k, __ATOMIC_RELAXED);
	__atomic_store_n(&page->lead_offset, 0, __ATOMIC_RELAXED);

	for (unsigned j = 1; j < k; j++)
		__atomic_store_n(&seg->pages[s + j].lead_offset, (uint8_t)j, __ATOMIC_RELAXED);
	__atomic_store_n(&page->owner_heap, (uintptr_t)h, __ATOMIC_RELEASE);
	__atomic_store_n(&page->capacity, 1U, __ATOMIC_RELEASE);

	__atomic_signal_fence(__ATOMIC_RELEASE);
	__minano_heap_unmark_warm_seg_locked(seg);
	seg->dirty_slices |= mask;
	seg->used_slices += k;
	seg->free_slices &= ~mask;
	__minano_heap_avail_sync_locked(h, seg);
	mi_slice_unlock(h);

	void *ret = (void *)dstart;
	if (zero_req) {
		if (!fresh_zero)
			clear_dirty_span((unsigned char *)ret, span_bytes, old_dirty, (unsigned)s, k);
		return ret;
	}
	if (!fresh_zero)
		*mi_slot_tag_ptr(ret) = 0;
	if (MI_UNLIKELY(__atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0))
		return __minano_malloc_perturb_tail(ret, req_n);
	return ret;
}

static void set_large_span_geometry(mi_page_t *page, unsigned new_k)
{
	size_t new_bytes = (size_t)new_k << MI_SLICE_SHIFT;
	__atomic_store_n(&page->slice_cnt, (uint8_t)new_k, __ATOMIC_RELAXED);
	__atomic_store_n(&page->stride, new_bytes, __ATOMIC_RELAXED);
	__atomic_store_n(&page->data_len, new_bytes, __ATOMIC_RELAXED);
	page->bump_cur = page->data_start + new_bytes;
	page->bump_end = page->data_start + new_bytes;
}

hidden __attribute__((__noinline__)) void *__minano_realloc_large_span(
	mi_segment_t *seg, mi_page_t *page, void *p, size_t n, size_t old_cap)
{
	size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
	if (n <= MI_MAX_BIN_OBJ_SIZE || n > MI_MAX_SPAN_OBJ_SIZE ||
	    (mthresh > 0 && mthresh < MI_MAX_SPAN_OBJ_SIZE && n >= mthresh) ||
	    __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0)
		return __minano_realloc_move(p, n, old_cap);

	unsigned old_k = __atomic_load_n(&page->slice_cnt, __ATOMIC_RELAXED);
	unsigned new_k = (unsigned)((n + MI_SLICE_SIZE - 1UL) >> MI_SLICE_SHIFT);
	if (new_k == old_k)
		return p;

	mi_heap_t *h = mi_tls_heap();
	if (h && __atomic_load_n(&page->owner_heap, __ATOMIC_ACQUIRE) == (uintptr_t)h) {
		unsigned s = (unsigned)(page - seg->pages);
		if (new_k < old_k) {
			mi_slice_lock(h);
			unsigned diff = old_k - new_k;
			uint32_t rel_mask = mi_slice_range_mask(s + new_k, diff);
			for (unsigned j = new_k; j < old_k; j++)
				__atomic_store_n(&seg->pages[s + j].lead_offset, 0, __ATOMIC_RELAXED);
			set_large_span_geometry(page, new_k);
			__atomic_signal_fence(__ATOMIC_RELEASE);
			/* Mark shrunk trailing slices dirty so a later calloc zeroes caller residue */
			seg->dirty_slices |= rel_mask;
			seg->free_slices |= rel_mask;
			seg->used_slices -= diff;
			__minano_heap_avail_sync_locked(h, seg);
			mi_slice_unlock(h);
			return p;
		}
		if (s + new_k <= MI_SLICES_PER_SEG) {
			unsigned extra = new_k - old_k;
			uint32_t need_mask = mi_slice_range_mask(s + old_k, extra);
			mi_slice_lock(h);
			if ((seg->free_slices & need_mask) != need_mask &&
			    __atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0)
				__minano_drain_heap_xfree_spans_locked(h);
			if ((seg->free_slices & need_mask) == need_mask) {
				seg->dirty_slices |= need_mask;
				seg->used_slices += extra;
				seg->free_slices &= ~need_mask;
				__minano_heap_avail_sync_locked(h, seg);
				for (unsigned j = old_k; j < new_k; j++)
					__atomic_store_n(&seg->pages[s + j].lead_offset, (uint8_t)j, __ATOMIC_RELAXED);
				set_large_span_geometry(page, new_k);
				mi_slice_unlock(h);
				return p;
			}
			mi_slice_unlock(h);
		}
	}
	return __minano_realloc_move(p, n, old_cap);
}
