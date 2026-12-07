#define _BSD_SOURCE
#include <sys/mman.h>
#include "minano_internal.h"

hidden mi_seg_bmap_root_t *__minano_seg_bmap;
hidden mi_segment_t *__minano_all_segs;
hidden mi_segment_t *__minano_free_segs;
hidden size_t __minano_free_seg_cnt;
hidden size_t __minano_warm_seg_cnt;
hidden size_t __minano_heap_warm_segs;
hidden mi_segment_t *__minano_abandoned_segs;

static void seg_all_add(mi_segment_t *seg)
{
	seg->all_prev = 0;
	seg->all_next = __minano_all_segs;
	if (__minano_all_segs)
		__minano_all_segs->all_prev = seg;
	__minano_all_segs = seg;
}

/* Caller must hold __minano_seg_lock (Rank 3) */
hidden void __minano_seg_all_remove(mi_segment_t *seg)
{
	if (seg->all_prev)
		seg->all_prev->all_next = seg->all_next;
	else
		__minano_all_segs = seg->all_next;
	if (seg->all_next)
		seg->all_next->all_prev = seg->all_prev;
	seg->all_prev = seg->all_next = 0;
}

/* Caller must hold __minano_seg_lock (Rank 3) */
static int __minano_seg_bmap_set(uintptr_t seg_addr)
{
	if (!mi_va_can_be_seg(seg_addr))
		return -1;
#if MI_PTR_64
	mi_bmap_t **l1 = __minano_seg_bmap;
	if (!l1)
		return -1;
	size_t l1_idx = seg_addr >> MI_SEG_L1_SHIFT;
	mi_bmap_t *leaf = __atomic_load_n(&l1[l1_idx], __ATOMIC_RELAXED);
	if (!leaf) {
		void *mem = __mmap(0, MI_SEG_L2_BYTES, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (mem == MAP_FAILED)
			return -1;
		__madvise(mem, MI_SEG_L2_BYTES, MADV_NOHUGEPAGE);
		leaf = (mi_bmap_t *)mem;
		__atomic_store_n(&l1[l1_idx], leaf, __ATOMIC_RELEASE);
	}
	size_t l2_idx = (seg_addr >> MI_SEG_SHIFT) & MI_SEG_L2_MASK;
	__atomic_fetch_or(&leaf[l2_idx >> MI_BMAP_SHIFT],
		MI_BMAP_ONE << (l2_idx & MI_BMAP_MASK), __ATOMIC_RELEASE);
	return 0;
#else
	size_t idx = seg_addr >> MI_SEG_SHIFT;
	__atomic_fetch_or(&__minano_seg_bmap[idx >> MI_BMAP_SHIFT],
		MI_BMAP_ONE << (idx & MI_BMAP_MASK), __ATOMIC_RELEASE);
	return 0;
#endif
}

/*
 * Computes the length (0..31) of the longest contiguous run of 1-bits in `m`
 * using a branch-minimal O(log W) prefix-AND binary search.
 */
static inline unsigned max_contiguous_slices(uint32_t m)
{
	if (!m)
		return 0;
	uint32_t m1 = m & (m >> 1);
	if (!m1)
		return 1;
	uint32_t m2 = m1 & (m1 >> 2);
	uint32_t m4 = m2 & (m2 >> 4);
	uint32_t m8 = m4 & (m4 >> 8);
	uint32_t cur;
	unsigned len;
	if (m8)      { cur = m8; len = 16; }
	else if (m4) { cur = m4; len = 8; }
	else if (m2) { cur = m2; len = 4; }
	else         { cur = m1; len = 2; }
	uint32_t t;
	if (len >= 16 && (t = cur & (m4 >> len)) != 0) { cur = t; len += 8; }
	if (len >= 8  && (t = cur & (m2 >> len)) != 0) { cur = t; len += 4; }
	if (len >= 4  && (t = cur & (m1 >> len)) != 0) { cur = t; len += 2; }
	if ((cur & (m >> len)) != 0)
		len += 1;
	return len;
}

/* Finds the lowest starting bit index of `k` contiguous 1-bits in `free_mask`, or -1 */
static inline int find_contiguous_slices(uint32_t free_mask, unsigned k)
{
	uint32_t m = free_mask;
	unsigned len = 1;
	while ((len << 1) <= k) {
		m &= (m >> len);
		len <<= 1;
	}
	if (len < k)
		m &= (m >> (k - len));
	return m ? __builtin_ctz(m) : -1;
}

/* Caller must hold h->slice_lock (Rank 2) */
hidden void __minano_heap_avail_remove_locked(mi_heap_t *h, mi_segment_t *seg)
{
	unsigned b = seg->avail_bin;
	if (!b)
		return;
	if (seg->avail_prev) {
		seg->avail_prev->avail_next = seg->avail_next;
	} else {
		h->avail_bins[b] = seg->avail_next;
		if (!h->avail_bins[b])
			h->avail_mask &= ~(1U << b);
	}
	if (seg->avail_next)
		seg->avail_next->avail_prev = seg->avail_prev;
	seg->avail_prev = seg->avail_next = 0;
	seg->avail_bin = 0;
}

static void heap_avail_update_locked(mi_heap_t *h, mi_segment_t *seg, int promote_head)
{
	unsigned b = max_contiguous_slices(seg->free_slices);
	if (seg->avail_bin == b && (!promote_head || h->avail_bins[b] == seg))
		return;
	__minano_heap_avail_remove_locked(h, seg);
	if (!b)
		return;
	seg->avail_prev = 0;
	seg->avail_next = h->avail_bins[b];
	if (h->avail_bins[b])
		h->avail_bins[b]->avail_prev = seg;
	h->avail_bins[b] = seg;
	h->avail_mask |= (1U << b);
	seg->avail_bin = (uint8_t)b;
}

hidden void __minano_heap_avail_sync_locked(mi_heap_t *h, mi_segment_t *seg)
{
	heap_avail_update_locked(h, seg, 0);
}

static inline mi_segment_t *heap_find_avail_seg_locked(mi_heap_t *h, unsigned k, int *out_s)
{
	mi_segment_t *seg = h->cur_seg;
	if (!seg || seg->avail_bin < k) {
		uint32_t eligible = h->avail_mask & (~0U << k);
		if (!eligible)
			return 0;
		/* Pick highest avail_bin so warm/mostly-empty segments stay MRU-clustered */
		unsigned b = 31U - (unsigned)__builtin_clz(eligible);
		seg = h->avail_bins[b];
		h->cur_seg = seg;
	}
	int s = find_contiguous_slices(seg->free_slices, k);
	if (MI_UNLIKELY(s <= 0))
		a_crash();
	*out_s = s;
	return seg;
}

hidden void __minano_heap_unmark_warm_seg_locked(mi_segment_t *seg)
{
	if (seg->is_warm_empty) {
		seg->is_warm_empty = 0;
		__atomic_sub_fetch(&__minano_heap_warm_segs, 1, __ATOMIC_RELAXED);
	}
}

static int heap_try_mark_warm_seg_locked(mi_segment_t *seg)
{
	if (seg->is_warm_empty || !seg->dirty_slices)
		return 1;
	for (;;) {
		size_t cur = __atomic_load_n(&__minano_heap_warm_segs, __ATOMIC_RELAXED);
		size_t gwarm = __atomic_load_n(&__minano_warm_seg_cnt, __ATOMIC_RELAXED);
		if (cur + gwarm >= MI_GLOBAL_WARM_BUDGET)
			return 0;
		if (__atomic_compare_exchange_n(&__minano_heap_warm_segs, &cur, cur + 1,
				1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
			seg->is_warm_empty = 1;
			return 1;
		}
	}
}

hidden void __minano_seg_purge_slices(mi_segment_t *seg, uint32_t mask, size_t *trimmed_bytes)
{
	while (mask) {
		unsigned s = (unsigned)__builtin_ctz(mask);
		if (__madvise((unsigned char *)seg + ((size_t)s << MI_SLICE_SHIFT),
				MI_SLICE_SIZE, MADV_DONTNEED) == 0 && trimmed_bytes)
			*trimmed_bytes += MI_SLICE_SIZE;
		mask &= mask - 1u;
	}
}

hidden void __minano_seg_purge_free_dirty(mi_segment_t *seg, size_t *trimmed_bytes)
{
	uint32_t pmask = seg->free_slices & seg->dirty_slices;
	if (pmask) {
		__minano_seg_purge_slices(seg, pmask, trimmed_bytes);
		seg->dirty_slices &= ~pmask;
	}
}

static int init_fresh_segment(mi_segment_t *seg, uintptr_t owner)
{
	if (!mi_va_can_be_seg((uintptr_t)seg))
		return -1;
	if (__mprotect((unsigned char *)seg + MI_SEG_GUARD_OFF,
			MI_SEG_GUARD_LEN, PROT_NONE) != 0 && errno != ENOSYS)
		return -1;
	seg->cookie = (uintptr_t)seg ^ __minano_secret;
	__atomic_store_n(&seg->owner_heap, owner, __ATOMIC_RELAXED);
	seg->avail_prev = seg->avail_next = 0;
	seg->free_slices = MI_SEG_INITIAL_FREE_SLICES;
	seg->dirty_slices = 0;
	seg->used_slices = 0;
	seg->abandoned_ops = 0;
	seg->is_warm_empty = 0;
	seg->avail_bin = 0;
	if (__minano_seg_bmap_set((uintptr_t)seg) != 0)
		return -1;
	seg_all_add(seg);
	return 0;
}

/* Caller must hold __minano_seg_lock (Rank 3) */
static mi_segment_t *__minano_alloc_segment_locked(mi_heap_t *h)
{
	if (!__minano_init_done) {
		__minano_global_init();
		if (!__minano_init_done)
			return 0;
	}
	if (__minano_free_segs) {
		mi_segment_t *seg = __minano_free_segs;
		mi_seg_check_cookie(seg);
		__minano_free_segs = seg->next;
		__minano_free_seg_cnt--;
		if (seg->dirty_slices &&
		    __atomic_load_n(&__minano_warm_seg_cnt, __ATOMIC_RELAXED) > 0)
			__atomic_sub_fetch(&__minano_warm_seg_cnt, 1, __ATOMIC_RELAXED);
		seg->next = seg->prev = 0;
		seg->avail_prev = seg->avail_next = 0;
		__atomic_store_n(&seg->owner_heap, (uintptr_t)h, __ATOMIC_RELAXED);
		seg->free_slices = MI_SEG_INITIAL_FREE_SLICES;
		seg->used_slices = 0;
		seg->abandoned_ops = 0;
		seg->is_warm_empty = 0;
		seg->avail_bin = 0;
		return seg;
	}

#if MI_PTR_64
	size_t count = libc.threaded ? 4 : 1;
#else
	size_t count = 1;
#endif
	size_t req = (count + 1) * MI_SEG_SIZE;
	void *raw = __mmap(0, req, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (raw == MAP_FAILED && count > 1) {
		count = 1;
		req = 2 * MI_SEG_SIZE;
		raw = __mmap(0, req, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	}
	if (raw == MAP_FAILED)
		return 0;

	uintptr_t u = (uintptr_t)raw;
	uintptr_t aligned = mi_align_up(u, MI_SEG_SIZE);
	size_t prefix = aligned - u;
	size_t suffix = (u + req) - (aligned + count * MI_SEG_SIZE);
	if (prefix)
		__munmap((void *)u, prefix);
	if (suffix)
		__munmap((void *)(aligned + count * MI_SEG_SIZE), suffix);
	__madvise((void *)aligned, count * MI_SEG_SIZE, MADV_NOHUGEPAGE);

	mi_segment_t *first = (mi_segment_t *)aligned;
	if (init_fresh_segment(first, (uintptr_t)h) != 0) {
		__munmap((void *)aligned, count * MI_SEG_SIZE);
		return 0;
	}
	for (size_t i = 1; i < count; i++) {
		mi_segment_t *extra = (mi_segment_t *)(aligned + i * MI_SEG_SIZE);
		if (init_fresh_segment(extra, MI_OWNER_FREE) != 0) {
			__munmap(extra, (count - i) * MI_SEG_SIZE);
			break;
		}
		extra->next = __minano_free_segs;
		__minano_free_segs = extra;
		__minano_free_seg_cnt++;
	}
	return first;
}

/* Caller must hold h->slice_lock (Rank 2) and __minano_seg_lock (Rank 3) */
hidden void __minano_heap_add_segment_locked(mi_heap_t *h, mi_segment_t *seg)
{
	seg->prev = 0;
	seg->next = h->seg_head;
	if (h->seg_head)
		h->seg_head->prev = seg;
	h->seg_head = seg;
	h->cur_seg = seg;
	h->seg_count++;
	__minano_heap_avail_sync_locked(h, seg);
	__atomic_store_n(&h->fast_seg, (uintptr_t)seg, __ATOMIC_RELEASE);
}

/* Caller must hold h->slice_lock (Rank 2) and __minano_seg_lock (Rank 3) */
hidden void __minano_heap_remove_segment_locked(mi_heap_t *h, mi_segment_t *seg)
{
	__minano_heap_avail_remove_locked(h, seg);
	if (seg->prev)
		seg->prev->next = seg->next;
	else
		h->seg_head = seg->next;
	if (seg->next)
		seg->next->prev = seg->prev;
	seg->prev = seg->next = 0;
	if (h->cur_seg == seg)
		h->cur_seg = h->seg_head;
	h->seg_count--;
	uintptr_t expected = (uintptr_t)seg;
	uintptr_t repl = (mi_tls_heap() == h && h->seg_head)
		? (uintptr_t)h->seg_head : MI_FAST_SEG_NONE;
	__atomic_compare_exchange_n(&h->fast_seg, &expected, repl,
		0, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
}

/*
 * Retains up to MI_HEAP_WARM_EMPTY_SEGS empty segments per heap (within the
 * global MI_GLOBAL_WARM_BUDGET cap) at the MRU head so bursty alloc/free loops
 * avoid repeated segment unmap/fault churn; detaches excess empty segments.
 * Caller must hold h->slice_lock (Rank 2).
 */
hidden mi_segment_t *__minano_detach_excess_empty_seg_locked(mi_heap_t *h, mi_segment_t *seg)
{
	if (seg->used_slices != 0)
		return 0;
	unsigned empty_total = 0;
	for (mi_segment_t *cur = h->avail_bins[MI_MAX_SPAN_SLICES]; cur; cur = cur->avail_next) {
		if (cur->used_slices == 0 && ++empty_total > MI_HEAP_WARM_EMPTY_SEGS)
			break;
	}
	if (empty_total <= MI_HEAP_WARM_EMPTY_SEGS && heap_try_mark_warm_seg_locked(seg)) {
		heap_avail_update_locked(h, seg, 1);
		h->cur_seg = seg;
		if (seg != h->seg_head) {
			mi_seg_lock();
			if (seg->prev)
				seg->prev->next = seg->next;
			if (seg->next)
				seg->next->prev = seg->prev;
			seg->prev = 0;
			seg->next = h->seg_head;
			if (h->seg_head)
				h->seg_head->prev = seg;
			h->seg_head = seg;
			mi_seg_unlock();
		}
		return 0;
	}
	__minano_heap_unmark_warm_seg_locked(seg);
	mi_seg_lock();
	__minano_heap_remove_segment_locked(h, seg);
	mi_seg_unlock();
	return seg;
}

static void cache_free_seg_locked(mi_segment_t *seg)
{
	__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
	seg->free_slices = MI_SEG_INITIAL_FREE_SLICES;
	seg->used_slices = 0;
	seg->abandoned_ops = 0;
	seg->next = __minano_free_segs;
	seg->prev = 0;
	__minano_free_segs = seg;
	__minano_free_seg_cnt++;
}

hidden void __minano_release_empty_segment(mi_segment_t *seg, int keep_warm)
{
	mi_seg_check_cookie(seg);
	seg->is_warm_empty = 0;
	if (keep_warm && seg->dirty_slices) {
		mi_seg_lock();
		size_t max_cached = libc.threaded ? MI_GLOBAL_MAX_FREE_SEGS : MI_SINGLE_THR_FREE_SEGS;
		size_t hwarm = __atomic_load_n(&__minano_heap_warm_segs, __ATOMIC_RELAXED);
		size_t gwarm = __atomic_load_n(&__minano_warm_seg_cnt, __ATOMIC_RELAXED);
		if (__minano_free_seg_cnt < max_cached &&
		    gwarm < MI_GLOBAL_WARM_SEGS &&
		    hwarm + gwarm < MI_GLOBAL_WARM_BUDGET) {
			cache_free_seg_locked(seg);
			__atomic_add_fetch(&__minano_warm_seg_cnt, 1, __ATOMIC_RELAXED);
			mi_seg_unlock();
			return;
		}
		mi_seg_unlock();
	}

	if (seg->dirty_slices) {
		__minano_seg_purge_slices(seg, seg->dirty_slices, 0);
		seg->dirty_slices = 0;
	}

	int do_unmap = 0;
	mi_seg_lock();
	size_t max_cached = libc.threaded ? MI_GLOBAL_MAX_FREE_SEGS : MI_SINGLE_THR_FREE_SEGS;
	if (__minano_free_seg_cnt < max_cached) {
		cache_free_seg_locked(seg);
	} else {
		mi_seg_bmap_clear((uintptr_t)seg);
		__minano_seg_all_remove(seg);
		do_unmap = 1;
	}
	mi_seg_unlock();

	if (do_unmap)
		__munmap(seg, MI_SEG_SIZE);
}

/*
 * Acquires `k` contiguous free slices on a segment owned by `h`.
 *   - Returns `seg != 0` with `h->slice_lock` HELD and `*out_s` in 1..31.
 *   - If `adopt_bin >= 0` and adopting an abandoned segment directly populates
 *     `h->pages[adopt_bin]`, sets `*adopted_page_out` and returns `0` UNLOCKED.
 *   - On allocation failure, returns `0` with `h->slice_lock` UNLOCKED.
 */
hidden mi_segment_t *__minano_acquire_seg_slices_locked(
	mi_heap_t *h, unsigned k, int adopt_bin, int *out_s, mi_page_t **adopted_page_out)
{
	if (adopted_page_out)
		*adopted_page_out = 0;

	mi_slice_lock(h);
	mi_segment_t *seg = heap_find_avail_seg_locked(h, k, out_s);

	if (!seg && __atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0) {
		if (__minano_drain_heap_xfree_spans_locked(h))
			seg = heap_find_avail_seg_locked(h, k, out_s);
	}

	if (!seg && __atomic_load_n(&__minano_abandoned_segs, __ATOMIC_RELAXED)) {
		mi_slice_unlock(h);
		__minano_reclaim_abandoned(h, 0, 0);
		if (adopt_bin >= 0) {
			mi_page_t *ready = h->pages[adopt_bin];
			if (ready && (ready->free || ready->bump_cur < ready->bump_end)) {
				*adopted_page_out = ready;
				return 0;
			}
		}
		mi_slice_lock(h);
		if (__atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0)
			__minano_drain_heap_xfree_spans_locked(h);
		seg = heap_find_avail_seg_locked(h, k, out_s);
	}

	if (!seg) {
		mi_seg_lock();
		seg = __minano_alloc_segment_locked(h);
		if (seg)
			__minano_heap_add_segment_locked(h, seg);
		mi_seg_unlock();
		if (!seg) {
			mi_slice_unlock(h);
			return 0;
		}
		int s = find_contiguous_slices(seg->free_slices, k);
		if (s <= 0) {
			mi_slice_unlock(h);
			return 0;
		}
		*out_s = s;
	}

	return seg;
}
