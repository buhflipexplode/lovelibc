#ifndef MINANO_INTERNAL_H
#define MINANO_INTERNAL_H

#include "atomic.h"
#include "syscall.h"
#include "libc.h"
#include "lock.h"
#include "pthread_impl.h"
#include "dynlink.h"
#include "fork_impl.h"
#include "minano.h"

struct mallinfo2;

/* --- Core state & fast-path helpers (minano.c) --- */
extern hidden const uint32_t __minano_bin_strides[MI_BIN_COUNT];
extern hidden volatile int __minano_heaps_lock[1];
extern hidden volatile int __minano_seg_lock[1];
extern hidden volatile int __minano_huge_lock[1];
extern hidden uint64_t __minano_secret;
extern hidden int __minano_init_done;
extern hidden int __minano_perturb;
extern hidden uint8_t __minano_slow_flags;
extern hidden struct mi_tunings __minano_tune;

hidden void __minano_ensure_tune(void);
hidden void __minano_global_init(void);
hidden void __minano_flush_mag_entries(mi_heap_t *h, int bin, uint32_t keep);
hidden void *__minano_malloc_perturb_tail(void *p, size_t n);
hidden void *__minano_realloc_move(void *p, size_t n, size_t old_cap);

/* --- Segment & 56-bit VA radix management (minano_seg.c) --- */
extern hidden mi_segment_t *__minano_all_segs;
extern hidden mi_segment_t *__minano_free_segs;
extern hidden size_t __minano_free_seg_cnt;
extern hidden size_t __minano_warm_seg_cnt;
extern hidden size_t __minano_heap_warm_segs;
extern hidden mi_segment_t *__minano_abandoned_segs;

hidden void __minano_seg_all_remove(mi_segment_t *seg);
hidden void __minano_seg_purge_slices(mi_segment_t *seg, uint32_t mask, size_t *trimmed_bytes);
hidden void __minano_seg_purge_free_dirty(mi_segment_t *seg, size_t *trimmed_bytes);
hidden void __minano_heap_unmark_warm_seg_locked(mi_segment_t *seg);
hidden void __minano_heap_avail_remove_locked(mi_heap_t *h, mi_segment_t *seg);
hidden void __minano_heap_avail_sync_locked(mi_heap_t *h, mi_segment_t *seg);
hidden void __minano_heap_add_segment_locked(mi_heap_t *h, mi_segment_t *seg);
hidden void __minano_heap_remove_segment_locked(mi_heap_t *h, mi_segment_t *seg);
hidden mi_segment_t *__minano_detach_excess_empty_seg_locked(mi_heap_t *h, mi_segment_t *seg);
hidden void __minano_release_empty_segment(mi_segment_t *seg, int keep_warm);
hidden mi_segment_t *__minano_acquire_seg_slices_locked(mi_heap_t *h, unsigned k,
	int adopt_bin, int *out_s, mi_page_t **adopted_page_out);

/* --- Bin pages, large spans & cross-thread reclamation (minano_page.c) --- */
hidden uint32_t __minano_page_collect_xthread(mi_page_t *page);
hidden int __minano_page_drain_and_can_release(mi_page_t *page);
hidden void __minano_segment_release_page_slices(mi_segment_t *seg, mi_page_t *page);
hidden void __minano_retire_or_relink_bin_page(mi_heap_t *h, mi_page_t *p);
hidden void __minano_detach_queued_bin_page(mi_heap_t *h, mi_page_t *target);
hidden void __minano_drain_delayed_xfree(mi_heap_t *h);
hidden int __minano_drain_heap_xfree_spans_locked(mi_heap_t *h);
hidden void __minano_detach_queued_span_locked(mi_heap_t *h, mi_page_t *target);
hidden void __minano_xfree_publish_slot(mi_page_t *page, void *p, uint32_t word_idx, mi_bmap_t bit);
hidden void __minano_return_slot_to_page(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page,
	void *p, uint32_t idx, int already_tagged);
hidden mi_page_t *__minano_alloc_fresh_page(mi_heap_t *h, int bin);
hidden void *__minano_alloc_large_span(mi_heap_t *h, size_t req_n, int zero_req);
hidden void *__minano_realloc_large_span(mi_segment_t *seg, mi_page_t *page,
	void *p, size_t n, size_t old_cap);

/* --- Thread heaps, abandoned adoption, trim & fork recovery (minano_heap.c) --- */
extern hidden mi_heap_t *__minano_active_heaps;

hidden mi_heap_t *__minano_get_or_init_heap(void);
hidden void __minano_reclaim_abandoned(mi_heap_t *adopt_heap, int purge_dirty, size_t *trimmed_bytes);
hidden void __minano_reclaim_abandoned_seg_hint(uintptr_t seg_addr);
hidden void __minano_trim_heap_pages(mi_heap_t *h, size_t *trimmed_bytes);
hidden void __minano_trim_other_heaps(mi_heap_t *caller, size_t *trimmed_bytes);
hidden void __minano_trim_free_heaps(size_t *trimmed_bytes);

/* --- Direct OS-mapped huge allocations (minano_huge.c) --- */
extern hidden size_t __minano_huge_cur_cnt;
extern hidden size_t __minano_huge_cur_bytes;
extern hidden size_t __minano_huge_max_cnt;
extern hidden size_t __minano_huge_max_bytes;
extern hidden size_t __minano_sys_max_bytes;

hidden void *__minano_alloc_huge(size_t len, size_t align, int zero_req);
hidden void __minano_free_huge(void *p);
hidden size_t __minano_usable_size_huge(void *p);
hidden void *__minano_realloc_huge(void *p, size_t n);

/* --- Control & statistics aggregation (minano_ctl.c) --- */
hidden void __minano_collect_stats(struct mallinfo2 *mi_out, size_t *bin_cnt,
	size_t *bin_bytes, size_t *sys_max_out);

/* --- Canonical lock rank helpers (Ranks 1 -> 2 -> 3 -> 4) --- */
static inline void mi_heaps_lock(void)          { LOCK(__minano_heaps_lock); }
static inline void mi_heaps_unlock(void)        { UNLOCK(__minano_heaps_lock); }
static inline void mi_slice_lock(mi_heap_t *h)  { LOCK(h->slice_lock); }
static inline void mi_slice_unlock(mi_heap_t *h){ UNLOCK(h->slice_lock); }
static inline void mi_seg_lock(void)            { LOCK(__minano_seg_lock); }
static inline void mi_seg_unlock(void)          { UNLOCK(__minano_seg_lock); }
static inline void mi_huge_lock(void)           { LOCK(__minano_huge_lock); }
static inline void mi_huge_unlock(void)         { UNLOCK(__minano_huge_lock); }

static inline mi_heap_t *mi_tls_heap(void)
{
#if defined(__x86_64__)
	mi_heap_t *h;
	__asm__ ("mov %%fs:%c1, %0" : "=r"(h) : "i"(offsetof(struct pthread, malloc_tls)));
	return h;
#else
	struct pthread *self = __pthread_self();
	return self ? (mi_heap_t *)self->malloc_tls : 0;
#endif
}

static inline void mi_seg_check_cookie(const mi_segment_t *seg)
{
	if (MI_UNLIKELY(seg->cookie != ((uintptr_t)seg ^ __minano_secret)))
		a_crash();
}

/*
 * Waits for any in-flight remote free on `page` to finish publishing its bit,
 * then traps if `bit` was concurrently set in `page->xfree_bmap[w]`.
 */
static inline void mi_check_no_concurrent_xfree(mi_page_t *page, uint32_t w, mi_bmap_t bit)
{
	if (MI_LIKELY(!libc.threaded)) {
		if (MI_UNLIKELY(page->xfree_bmap[w] & bit))
			a_crash();
		return;
	}
	while (MI_UNLIKELY(__atomic_load_n(&page->xfree_inflight, __ATOMIC_ACQUIRE) != 0))
		a_spin();
	if (MI_UNLIKELY(__atomic_load_n(&page->xfree_bmap[w], __ATOMIC_ACQUIRE) & bit))
		a_crash();
}

static inline void mi_heap_link_page_front(mi_heap_t *h, int bin, mi_page_t *page)
{
	mi_page_t *head = h->pages[bin];
	page->prev = 0;
	page->next = head;
	if (head)
		head->prev = page;
	else
		h->pages_tail[bin] = page;
	h->pages[bin] = page;
	page->in_bin = 1;
}

static inline void mi_heap_unlink_page(mi_heap_t *h, int bin, mi_page_t *page)
{
	if (!page->in_bin)
		return;
	if (page->prev)
		page->prev->next = page->next;
	else
		h->pages[bin] = page->next;
	if (page->next)
		page->next->prev = page->prev;
	else
		h->pages_tail[bin] = page->prev;
	page->prev = page->next = 0;
	page->in_bin = 0;
}

/*
 * Zeroes [p, p + n) while skipping 4 KiB sub-ranges that are already all-zero,
 * avoiding write faults on clean kernel zero pages inside recycled dirty slices.
 */
static inline void mi_clear_dirty_pages(unsigned char *p, size_t n)
{
	typedef uint64_t __attribute__((__may_alias__)) u64a_t;
	if (n < MI_OS_PAGE_SIZE) {
		memset(p, 0, n);
		return;
	}
	unsigned char *pp = p + n;
	size_t i = (uintptr_t)pp & (MI_OS_PAGE_SIZE - 1UL);
	for (;;) {
		if (i)
			pp = memset(pp - i, 0, i);
		if ((size_t)(pp - p) < MI_OS_PAGE_SIZE) {
			if (pp > p)
				memset(p, 0, (size_t)(pp - p));
			return;
		}
		for (i = MI_OS_PAGE_SIZE; i; i -= 2 * sizeof(u64a_t), pp -= 2 * sizeof(u64a_t)) {
			if (((const u64a_t *)pp)[-1] | ((const u64a_t *)pp)[-2])
				break;
		}
	}
}

#endif
