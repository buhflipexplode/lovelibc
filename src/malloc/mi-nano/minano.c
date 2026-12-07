#define _BSD_SOURCE
#include <stdlib.h>
#include <malloc.h>
#include "minano_internal.h"

/*
 * 80 size classes spanning 16 B .. 64 KiB:
 *   bins  0..15 : exact 16-byte multiples (16 B .. 256 B)
 *   bins 16..79 : 8-step logarithmic spacing per power of two (<= 12.5% waste)
 */
hidden const uint32_t __minano_bin_strides[MI_BIN_COUNT] = {
	16,    32,    48,    64,    80,    96,    112,   128,
	144,   160,   176,   192,   208,   224,   240,   256,
	288,   320,   352,   384,   416,   448,   480,   512,
	576,   640,   704,   768,   832,   896,   960,   1024,
	1152,  1280,  1408,  1536,  1664,  1792,  1920,  2048,
	2304,  2560,  2816,  3072,  3328,  3584,  3840,  4096,
	4608,  5120,  5632,  6144,  6656,  7168,  7680,  8192,
	9216,  10240, 11264, 12288, 13312, 14336, 15360, 16384,
	18432, 20480, 22528, 24576, 26624, 28672, 30720, 32768,
	36864, 40960, 45056, 49152, 53248, 57344, 61440, 65536
};

/* Direct table mapping 16-byte word count ((n + 15) >> 4) -> bin for n <= 1024 */
static const uint8_t small_w2bin[MI_SMALL_DIRECT_LEN] = {
	0,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
	16, 16, 17, 17, 18, 18, 19, 19, 20, 20, 21, 21, 22, 22, 23, 23,
	24, 24, 24, 24, 25, 25, 25, 25, 26, 26, 26, 26, 27, 27, 27, 27,
	28, 28, 28, 28, 29, 29, 29, 29, 30, 30, 30, 30, 31, 31, 31, 31
};

hidden volatile int __minano_heaps_lock[1];
hidden volatile int __minano_seg_lock[1];
hidden volatile int __minano_huge_lock[1];
hidden uint64_t __minano_secret;
hidden int __minano_init_done;
hidden int __minano_perturb;
hidden uint8_t __minano_slow_flags;
hidden struct mi_tunings __minano_tune;

/* Caller must hold __minano_huge_lock (Rank 4) */
hidden void __minano_ensure_tune(void)
{
	if (!__minano_tune.init) {
		__minano_tune.trim_threshold = 128 * 1024;
		__minano_tune.top_pad = 128 * 1024;
		__minano_tune.mmap_threshold = MI_MAX_SPAN_OBJ_SIZE;
		__minano_tune.mmap_max = 65536;
		__minano_tune.check_action = 3;
		__minano_tune.arena_test = 8;
		__minano_tune.arena_max = 0;
		__minano_tune.mxfast = 64 * sizeof(size_t) / 4;
		__minano_tune.init = 1;
	}
}

static uint64_t obtain_secret(void)
{
	uint64_t s = (uintptr_t)&s ^ MI_SPLITMIX_GAMMA;
	if (libc.auxv) {
		for (size_t i = 0; libc.auxv[i]; i += 2) {
			if (libc.auxv[i] == AT_RANDOM && libc.auxv[i + 1]) {
				uint64_t r1, r2;
				memcpy(&r1, (const char *)libc.auxv[i + 1], sizeof(r1));
				memcpy(&r2, (const char *)libc.auxv[i + 1] + sizeof(r1), sizeof(r2));
				s ^= r1 ^ mi_rotl64(r2, 29);
				break;
			}
		}
	}
	s = mi_splitmix64(&s);
	return s ? s : UINT64_C(0xa5a55a5af0f00f0f);
}

/* Caller holds __minano_seg_lock (Rank 3); acquires __minano_huge_lock (Rank 4) */
hidden void __minano_global_init(void)
{
	if (__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		return;
	size_t bmap_bytes = MI_SEG_BMAP_BYTES;
	void *bm = __mmap(0, bmap_bytes, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (bm == MAP_FAILED)
		bm = __mmap(0, bmap_bytes, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (bm == MAP_FAILED)
		return;
	/* Keep THP=[always] from backing sparse 4 KiB L1 directory pages with 2 MiB THPs */
	__madvise(bm, bmap_bytes, MADV_NOHUGEPAGE);
	__minano_secret = obtain_secret();
	mi_huge_lock();
	__minano_ensure_tune();
	mi_huge_unlock();
	__atomic_store_n(&__minano_seg_bmap, (mi_seg_bmap_root_t *)bm, __ATOMIC_RELEASE);
	__atomic_store_n(&__minano_init_done, 1, __ATOMIC_RELEASE);
}

static inline uint16_t default_mag_cap(int bin)
{
	return (bin < 16) ? 64u : ((bin < 32) ? 32u : ((bin < 48) ? 16u : 8u));
}

static inline void check_heap_pending_trim(mi_heap_t *h)
{
	if (MI_UNLIKELY(__atomic_load_n(&h->need_trim, __ATOMIC_RELAXED) != 0)) {
		__atomic_store_n(&h->need_trim, 0, __ATOMIC_RELAXED);
		__minano_trim_heap_pages(h, 0);
	}
}

/*
 * Pops one freelist slot `p` from `page->free`, verifying its encoded slot
 * index, next-pointer bounds/alignment, and clear owner_bmap bit.
 */
static inline void pop_one_page_free_unchecked_tag(mi_page_t *page, void *p)
{
	uint64_t raw = mi_dec_slot_raw(*(const uint64_t *)p, p, page->xor_key);
	uint32_t idx = (uint32_t)(uint16_t)raw;
	uintptr_t next = mi_dec_slot_next(raw, p);
	if (MI_UNLIKELY(idx >= page->capacity ||
	                (next && (((next - page->data_start) >= page->data_len) |
	                          (next & MI_ALIGN_MASK)))))
		a_crash();
	mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);
	if (MI_UNLIKELY(page->owner_bmap[idx >> MI_BMAP_SHIFT] & bit))
		a_crash();
	page->owner_bmap[idx >> MI_BMAP_SHIFT] |= bit;
	page->free = (void *)next;
	__atomic_store_n(&page->used,
		__atomic_load_n(&page->used, __ATOMIC_RELAXED) + 1U, __ATOMIC_RELAXED);
}

static inline void pop_one_page_free(mi_page_t *page, void *p, uint64_t secret)
{
	if (MI_UNLIKELY(*mi_slot_tag_cptr(p) != mi_free_tag((uintptr_t)p, secret)))
		a_crash();
	pop_one_page_free_unchecked_tag(page, p);
}

/*
 * Returns the head slot of `page->free` to the caller and batch-preloads up to
 * 75% of the TLS magazine capacity. Preloaded slots keep their +8 canary tag
 * intact until popped from `mag_slots` so UAF writes inside the magazine trap.
 */
static __attribute__((__noinline__)) void *refill_mag_from_page_free(
	mi_heap_t *h, int bin, mi_page_t *page)
{
	uint64_t secret = h->secret_copy;
	void *first = page->free;
	pop_one_page_free(page, first, secret);
	*mi_slot_tag_ptr(first) = 0;

	uint32_t cap = h->mag_hdr[bin].cap;
	uint32_t target = cap - (cap >> 2);
	uint32_t top = h->mag_hdr[bin].top;
	uintptr_t *slots = h->mag_slots[bin];
	uintptr_t mkey = h->mag_key;
	while (top < target && page->free) {
		void *s = page->free;
		pop_one_page_free_unchecked_tag(page, s);
		slots[top++] = (uintptr_t)s ^ mkey;
	}
	__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)top, __ATOMIC_RELAXED);
	return first;
}

static inline void zero_bin_slot(void *p, size_t stride)
{
	if (stride <= MI_OS_PAGE_SIZE)
		memset(p, 0, stride);
	else
		mi_clear_dirty_pages((unsigned char *)p, stride);
}

hidden __attribute__((__noinline__)) void *__minano_malloc_perturb_tail(void *p, size_t n)
{
	int pb = __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED);
	if (pb && p && n)
		memset(p, (unsigned char)(pb ^ 0xff), n);
	return p;
}

static void *alloc_from_ready_page(mi_heap_t *h, int bin, mi_page_t *p,
                                   size_t req_n, int zero_req, int use_mag)
{
	void *ret;
	size_t stride = p->stride;
	if (p->free) {
		if (use_mag) {
			ret = refill_mag_from_page_free(h, bin, p);
		} else {
			ret = p->free;
			pop_one_page_free(p, ret, h->secret_copy);
			*mi_slot_tag_ptr(ret) = 0;
		}
		if (zero_req) {
			zero_bin_slot(ret, stride);
			return ret;
		}
		if (MI_UNLIKELY(__atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0))
			return __minano_malloc_perturb_tail(ret, req_n);
		return ret;
	}

	ret = (void *)p->bump_cur;
	uint32_t idx = p->bump_idx++;
	p->bump_cur += stride;
	__atomic_store_n(&p->used,
		__atomic_load_n(&p->used, __ATOMIC_RELAXED) + 1U, __ATOMIC_RELAXED);
	p->owner_bmap[idx >> MI_BMAP_SHIFT] |= (MI_BMAP_ONE << (idx & MI_BMAP_MASK));
	if (zero_req) {
		if (!p->is_zero)
			zero_bin_slot(ret, stride);
		return ret;
	}
	if (!p->is_zero)
		*mi_slot_tag_ptr(ret) = 0;
	if (MI_UNLIKELY(__atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0))
		return __minano_malloc_perturb_tail(ret, req_n);
	return ret;
}

static __attribute__((__noinline__)) void *malloc_bin_slow(
	mi_heap_t *h, int bin, size_t req_n, int zero_req)
{
	if (!h) {
		h = __minano_get_or_init_heap();
		if (MI_UNLIKELY(!h))
			return __minano_alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);
	}
	check_heap_pending_trim(h);

	if (MI_UNLIKELY(__atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) != 0)) {
		size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
		if (mthresh > 0 && mthresh <= MI_MAX_BIN_OBJ_SIZE && req_n >= mthresh)
			return __minano_alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);
	}

	int use_mag = (bin < MI_MAG_BINS);
	if (use_mag) {
		if (!h->mag_hdr[bin].cap)
			h->mag_hdr[bin].cap = default_mag_cap(bin);
		uint32_t top = h->mag_hdr[bin].top;
		if (top > 0) {
			top--;
			__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)top, __ATOMIC_RELAXED);
			uintptr_t pa = h->mag_slots[bin][top] ^ h->mag_key;
			void *p = (void *)pa;
			if (MI_UNLIKELY(*mi_slot_tag_cptr(p) != mi_free_tag(pa, h->secret_copy)))
				a_crash();
			if (zero_req) {
				zero_bin_slot(p, __minano_bin_strides[bin]);
				return p;
			}
			*mi_slot_tag_ptr(p) = 0;
			if (MI_UNLIKELY(__atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0))
				return __minano_malloc_perturb_tail(p, req_n);
			return p;
		}
	}

	/*
	 * O(1) active-page search: if the bin head has neither local free slots
	 * nor collected xthread frees, unlink and retire it (MI_XFREE_FULL) with
	 * a SEQ_CST double-check so the next remote free re-enqueues it onto
	 * h->delayed_xfree instead of leaving full pages in h->pages[bin].
	 */
	for (;;) {
		mi_page_t *head = h->pages[bin];
		if (head) {
			if (MI_LIKELY(head->free || head->bump_cur < head->bump_end))
				return alloc_from_ready_page(h, bin, head, req_n, zero_req, use_mag);
			__minano_page_collect_xthread(head);
			if (head->free)
				return alloc_from_ready_page(h, bin, head, req_n, zero_req, use_mag);

			mi_heap_unlink_page(h, bin, head);
			__atomic_store_n(&head->xfree_state, MI_XFREE_FULL, __ATOMIC_SEQ_CST);
			if (MI_UNLIKELY(__atomic_load_n(&head->xfree_summary, __ATOMIC_SEQ_CST) != 0)) {
				uint32_t exp = MI_XFREE_FULL;
				if (__atomic_compare_exchange_n(&head->xfree_state, &exp, MI_XFREE_NORMAL,
						0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
					__minano_page_collect_xthread(head);
					if (head->free) {
						mi_heap_link_page_front(h, bin, head);
						return alloc_from_ready_page(h, bin, head, req_n, zero_req, use_mag);
					}
					__atomic_store_n(&head->xfree_state, MI_XFREE_FULL, __ATOMIC_SEQ_CST);
				}
			}
			continue;
		}
		if (__atomic_load_n(&h->delayed_xfree, __ATOMIC_ACQUIRE) != 0) {
			__minano_drain_delayed_xfree(h);
			if (h->pages[bin])
				continue;
		}
		break;
	}

	mi_page_t *fresh = __minano_alloc_fresh_page(h, bin);
	if (!fresh) {
		errno = ENOMEM;
		return 0;
	}
	return alloc_from_ready_page(h, bin, fresh, req_n, zero_req, use_mag);
}

static __attribute__((__noinline__)) void *malloc_large_or_init(
	mi_heap_t *h, size_t n, int zero_req)
{
	if (MI_UNLIKELY(n >= MI_MAX_ALLOC_SIZE)) {
		errno = ENOMEM;
		return 0;
	}
	size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
	if (n > MI_MAX_SPAN_OBJ_SIZE ||
	    (mthresh > 0 && mthresh < MI_MAX_SPAN_OBJ_SIZE && n >= mthresh))
		return __minano_alloc_huge(n, MI_ALIGN_UNIT, zero_req);
	if (n > MI_MAX_BIN_OBJ_SIZE)
		return __minano_alloc_large_span(h, n, zero_req);
	return malloc_bin_slow(h, mi_size_to_bin(n), n, zero_req);
}

void *__libc_malloc_impl(size_t n)
{
	mi_heap_t *h = mi_tls_heap();
	if (MI_LIKELY(h != 0)) {
		int bin;
		if (MI_LIKELY(n <= MI_SMALL_DIRECT_MAX)) {
			bin = small_w2bin[(n + MI_ALIGN_MASK) >> MI_ALIGN_SHIFT];
		} else if (MI_LIKELY(n <= MI_MED_DIRECT_MAX)) {
			bin = mi_size_to_bin_gt256(n);
		} else {
			return malloc_large_or_init(h, n, 0);
		}

		if (MI_UNLIKELY(__atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) != 0))
			return malloc_bin_slow(h, bin, n, 0);

		uint32_t top = h->mag_hdr[bin].top;
		if (MI_LIKELY(top > 0)) {
			top--;
			__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)top, __ATOMIC_RELAXED);
			uintptr_t pa = h->mag_slots[bin][top] ^ h->mag_key;
			void *p = (void *)pa;
			if (MI_UNLIKELY(*mi_slot_tag_cptr(p) != mi_free_tag(pa, h->secret_copy)))
				a_crash();
			*mi_slot_tag_ptr(p) = 0;
			return p;
		}
		return malloc_bin_slow(h, bin, n, 0);
	}
	return malloc_large_or_init(0, n, 0);
}

static __attribute__((__noinline__)) void *calloc_zero_tail(void *p, size_t stride)
{
	if (stride <= MI_OS_PAGE_SIZE)
		return memset(p, 0, stride);
	mi_clear_dirty_pages((unsigned char *)p, stride);
	return p;
}

hidden void *__libc_calloc_impl(size_t n)
{
	mi_heap_t *h = mi_tls_heap();
	if (MI_LIKELY(h != 0 && n <= MI_MED_DIRECT_MAX)) {
		int bin = (n <= MI_SMALL_DIRECT_MAX)
			? small_w2bin[(n + MI_ALIGN_MASK) >> MI_ALIGN_SHIFT]
			: mi_size_to_bin_gt256(n);

		if (MI_UNLIKELY(__atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) != 0))
			return malloc_bin_slow(h, bin, n, 1);

		uint32_t top = h->mag_hdr[bin].top;
		if (MI_LIKELY(top > 0)) {
			top--;
			__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)top, __ATOMIC_RELAXED);
			uintptr_t pa = h->mag_slots[bin][top] ^ h->mag_key;
			void *p = (void *)pa;
			if (MI_UNLIKELY(*mi_slot_tag_cptr(p) != mi_free_tag(pa, h->secret_copy)))
				a_crash();
			if (bin < 4) {
				uint64_t *w = (uint64_t *)p;
				w[0] = 0; w[1] = 0;
				if (bin > 0) {
					w[2] = 0; w[3] = 0;
					if (bin > 1) {
						w[4] = 0; w[5] = 0;
						if (bin > 2) { w[6] = 0; w[7] = 0; }
					}
				}
				return p;
			}
			return calloc_zero_tail(p, __minano_bin_strides[bin]);
		}
		return malloc_bin_slow(h, bin, n, 1);
	}
	return malloc_large_or_init(h, n, 1);
}

/*
 * Dekker cross-thread double-free barrier (owner side):
 *   1. store_slot_tag_ordered writes the +8 canary tag with SEQ_CST ordering.
 *   2. check_no_concurrent_xfree waits for any remote free that entered
 *      xfree_publish_slot before our SEQ_CST store to finish setting xfree_bmap,
 *      then traps if xfree_bmap[w] has `bit` set.
 * Conversely, any remote free entering after our SEQ_CST store observes the
 * canary tag in xfree_publish_slot and traps there.
 */
static inline void store_slot_tag_ordered(void *p, uintptr_t tag)
{
	if (MI_LIKELY(!libc.threaded)) {
		*mi_slot_tag_ptr(p) = tag;
		return;
	}
#if defined(__x86_64__) || defined(__i386__)
	__atomic_exchange_n(mi_slot_tag_ptr(p), tag, __ATOMIC_SEQ_CST);
#else
	__atomic_store_n(mi_slot_tag_ptr(p), tag, __ATOMIC_RELEASE);
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

hidden __attribute__((__noinline__)) void __minano_flush_mag_entries(
	mi_heap_t *h, int bin, uint32_t keep)
{
	uintptr_t *slots = h->mag_slots[bin];
	uint32_t top = h->mag_hdr[bin].top;
	uintptr_t mkey = h->mag_key;
	uint64_t secret = h->secret_copy;

	while (top > keep) {
		--top;
		/* Decrement top before returning the slot so fork() salvage never double-counts */
		__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)top, __ATOMIC_RELAXED);
		__atomic_signal_fence(__ATOMIC_RELEASE);
		uintptr_t pa = slots[top] ^ mkey;
		void *p = (void *)pa;
		if (MI_UNLIKELY(*mi_slot_tag_cptr(p) != mi_free_tag(pa, secret)))
			a_crash();

		mi_segment_t *seg = (mi_segment_t *)(pa & MI_SEG_MASK);
		size_t slice_idx = (pa & MI_SEG_OFFSET_MASK) >> MI_SLICE_SHIFT;
		mi_page_t *page = &seg->pages[slice_idx];
		page -= __atomic_load_n(&page->lead_offset, __ATOMIC_RELAXED);

		uint64_t rel = pa - page->data_start;
		uint32_t idx = (uint32_t)(mi_rotr64(rel, page->shift) * page->inv64_odd);
		__minano_return_slot_to_page(h, seg, page, p, idx, 1);
	}
}

static __attribute__((__noinline__)) void free_local_slow(
	mi_heap_t *h, mi_segment_t *seg, mi_page_t *page, void *p, uint32_t idx, uintptr_t tag)
{
	int pb = __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED);
	if (pb)
		memset(p, (unsigned char)pb, page->stride);

	int bin = page->bin;
	if (bin < MI_MAG_BINS) {
		uint32_t cap = h->mag_hdr[bin].cap;
		if (cap > 0) {
			uint32_t w = idx >> MI_BMAP_SHIFT;
			mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);
			store_slot_tag_ordered(p, tag);
			mi_check_no_concurrent_xfree(page, w, bit);
			__minano_flush_mag_entries(h, bin, cap >> 1);
			uint32_t top = h->mag_hdr[bin].top;
			h->mag_slots[bin][top] = (uintptr_t)p ^ h->mag_key;
			__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)(top + 1), __ATOMIC_RELAXED);
			check_heap_pending_trim(h);
			return;
		}
	}

	if (pb)
		store_slot_tag_ordered(p, tag);
	__minano_return_slot_to_page(h, seg, page, p, idx, pb ? 1 : 0);
	check_heap_pending_trim(h);
}

static __attribute__((__noinline__)) void free_no_tls_slow(void *p)
{
	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & MI_ALIGN_MASK) != 0))
		a_crash();

	if (!mi_seg_bmap_test(v)) {
		__minano_free_huge(p);
		return;
	}

	mi_segment_t *seg = (mi_segment_t *)(v & MI_SEG_MASK);
	size_t slice_idx = (v & MI_SEG_OFFSET_MASK) >> MI_SLICE_SHIFT;
	if (MI_UNLIKELY(slice_idx == 0))
		a_crash();
	mi_page_t *page = &seg->pages[slice_idx];
	page -= __atomic_load_n(&page->lead_offset, __ATOMIC_RELAXED);

	uint64_t rel = v - page->data_start;
	uint64_t idx = mi_rotr64(rel, page->shift) * page->inv64_odd;
	if (MI_UNLIKELY(idx >= __atomic_load_n(&page->capacity, __ATOMIC_ACQUIRE)))
		a_crash();
	uint32_t w = (uint32_t)(idx >> MI_BMAP_SHIFT);
	mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);
	if (MI_UNLIKELY(!(__atomic_load_n(&page->owner_bmap[w], __ATOMIC_RELAXED) & bit)))
		a_crash();

	mi_heap_t *h = __minano_get_or_init_heap();
	uint64_t secret = h ? h->secret_copy : __minano_secret;
	uintptr_t tag = mi_free_tag(v, secret);
	if (MI_UNLIKELY(__atomic_load_n(mi_slot_tag_cptr(p), __ATOMIC_ACQUIRE) == tag))
		a_crash();

	if (h && __atomic_load_n(&page->owner_heap, __ATOMIC_ACQUIRE) == (uintptr_t)h) {
		free_local_slow(h, seg, page, p, (uint32_t)idx, tag);
		return;
	}

	__minano_xfree_publish_slot(page, p, w, bit);
	if (h)
		check_heap_pending_trim(h);
}

/*
 * Exact slot-index recovery & interior-pointer trap:
 *   Every stride = odd * 2^shift with odd in {1,3,5,7,9,11,13,15}.
 *   For rel = v - page->data_start:
 *     - If rel is an exact multiple idx * stride (0 <= idx < capacity),
 *       rotr64(rel, shift) == idx * odd, and multiplying by odd^-1 mod 2^64
 *       recovers idx < capacity in two instructions without integer division.
 *     - If rel is not divisible by 2^shift, rotr64 sets high bits >= 2^48; if
 *       not divisible by odd, modular multiplication wraps to >= 2^64 / odd.
 *       Both cases produce idx >= capacity and trap immediately.
 */
void __libc_free(void *p)
{
	if (!p)
		return;

	mi_heap_t *h = mi_tls_heap();
	if (MI_UNLIKELY(!h)) {
		free_no_tls_slow(p);
		return;
	}

	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & MI_ALIGN_MASK) != 0))
		a_crash();

	uintptr_t seg_base = v & MI_SEG_MASK;
	mi_segment_t *seg = (mi_segment_t *)seg_base;
	int is_local = 1;
	if (MI_UNLIKELY(seg_base != __atomic_load_n(&h->fast_seg, __ATOMIC_ACQUIRE))) {
		if (MI_UNLIKELY(!mi_seg_bmap_test(v))) {
			__minano_free_huge(p);
			return;
		}
		if (__atomic_load_n(&seg->owner_heap, __ATOMIC_ACQUIRE) == (uintptr_t)h)
			__atomic_store_n(&h->fast_seg, seg_base, __ATOMIC_RELAXED);
		else
			is_local = 0;
	}

	size_t slice_idx = (v & MI_SEG_OFFSET_MASK) >> MI_SLICE_SHIFT;
	if (MI_UNLIKELY(slice_idx == 0))
		a_crash();

	mi_page_t *page = &seg->pages[slice_idx];
	page -= __atomic_load_n(&page->lead_offset, __ATOMIC_RELAXED);

	uint64_t rel = v - page->data_start;
	uint64_t idx = mi_rotr64(rel, page->shift) * page->inv64_odd;
	if (MI_UNLIKELY(idx >= __atomic_load_n(&page->capacity, __ATOMIC_ACQUIRE)))
		a_crash();

	uint32_t w = (uint32_t)(idx >> MI_BMAP_SHIFT);
	mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);
	if (MI_UNLIKELY(!(__atomic_load_n(&page->owner_bmap[w], __ATOMIC_RELAXED) & bit)))
		a_crash();

	uintptr_t tag = mi_free_tag(v, h->secret_copy);
	if (MI_UNLIKELY(__atomic_load_n(mi_slot_tag_cptr(p), __ATOMIC_ACQUIRE) == tag))
		a_crash();

	if (MI_UNLIKELY(!is_local)) {
		__minano_xfree_publish_slot(page, p, w, bit);
		check_heap_pending_trim(h);
		return;
	}

	int bin = page->bin;
	if (MI_LIKELY(bin < MI_MAG_BINS &&
	              __atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) == 0)) {
		uint32_t top = h->mag_hdr[bin].top;
		uint32_t cap = h->mag_hdr[bin].cap;
		if (MI_LIKELY(top < cap)) {
			store_slot_tag_ordered(p, tag);
			mi_check_no_concurrent_xfree(page, w, bit);
			h->mag_slots[bin][top] = v ^ h->mag_key;
			__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)(top + 1), __ATOMIC_RELAXED);
			return;
		}
	}

	free_local_slow(h, seg, page, p, (uint32_t)idx, tag);
}

static inline mi_page_t *validate_seg_live_page(uintptr_t v, mi_segment_t **seg_out)
{
	mi_segment_t *seg = (mi_segment_t *)(v & MI_SEG_MASK);
	size_t slice_idx = (v & MI_SEG_OFFSET_MASK) >> MI_SLICE_SHIFT;
	if (MI_UNLIKELY(slice_idx == 0))
		a_crash();
	mi_page_t *page = &seg->pages[slice_idx];
	page -= __atomic_load_n(&page->lead_offset, __ATOMIC_RELAXED);
	uint64_t rel = v - page->data_start;
	uint64_t idx = mi_rotr64(rel, page->shift) * page->inv64_odd;
	if (MI_UNLIKELY(idx >= __atomic_load_n(&page->capacity, __ATOMIC_ACQUIRE)))
		a_crash();
	mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);
	if (MI_UNLIKELY(!(__atomic_load_n(&page->owner_bmap[idx >> MI_BMAP_SHIFT], __ATOMIC_RELAXED) & bit)))
		a_crash();
	if (MI_UNLIKELY(__atomic_load_n(&page->xfree_bmap[idx >> MI_BMAP_SHIFT], __ATOMIC_ACQUIRE) & bit))
		a_crash();
	if (MI_UNLIKELY(__atomic_load_n(mi_slot_tag_cptr((const void *)v), __ATOMIC_ACQUIRE) ==
	                mi_free_tag(v, __minano_secret)))
		a_crash();
	if (seg_out)
		*seg_out = seg;
	return page;
}

size_t malloc_usable_size(void *p)
{
	if (!p)
		return 0;
	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & MI_ALIGN_MASK) != 0))
		a_crash();

	if (MI_LIKELY(mi_seg_bmap_test(v)))
		return __atomic_load_n(&validate_seg_live_page(v, 0)->stride, __ATOMIC_RELAXED);

	return __minano_usable_size_huge(p);
}

hidden __attribute__((__noinline__)) void *__minano_realloc_move(void *p, size_t n, size_t old_cap)
{
	void *np = __libc_malloc_impl(n);
	if (!np)
		return 0;
	size_t copy = n < old_cap ? n : old_cap;
	if (copy)
		memcpy(np, p, copy);
	__libc_free(p);
	return np;
}

void *__libc_realloc(void *p, size_t n)
{
	if (!p)
		return __libc_malloc_impl(n);
	if (MI_UNLIKELY(n >= MI_MAX_ALLOC_SIZE)) {
		errno = ENOMEM;
		return 0;
	}

	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & MI_ALIGN_MASK) != 0))
		a_crash();

	if (MI_LIKELY(mi_seg_bmap_test(v))) {
		mi_segment_t *seg;
		mi_page_t *page = validate_seg_live_page(v, &seg);
		size_t old_cap = __atomic_load_n(&page->stride, __ATOMIC_RELAXED);
		if (MI_UNLIKELY(page->bin == MI_BIN_LARGE_SPAN))
			return __minano_realloc_large_span(seg, page, p, n, old_cap);
		if (n <= old_cap && (old_cap <= 64UL || n >= (old_cap >> 1)) &&
		    __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) == 0)
			return p;
		return __minano_realloc_move(p, n, old_cap);
	}

	return __minano_realloc_huge(p, n);
}

static void *aligned_alloc_internal(size_t align, size_t len, int check_replaced)
{
	if (MI_UNLIKELY(align == 0 || (align & (align - 1UL)) != 0)) {
		errno = EINVAL;
		return 0;
	}
	if (MI_UNLIKELY(len > SIZE_MAX - align || len >= MI_MAX_ALLOC_SIZE)) {
		errno = ENOMEM;
		return 0;
	}
	if (MI_UNLIKELY(check_replaced && __malloc_replaced && !__aligned_alloc_replaced)) {
		errno = ENOMEM;
		return 0;
	}

	if (align <= MI_ALIGN_UNIT)
		return __libc_malloc_impl(len);

	/*
	 * Every bin page starts on a 64 KiB slice boundary, so any bin whose
	 * stride is a multiple of `align` naturally yields `align`-aligned slots.
	 */
	if (align <= MI_SLICE_SIZE && len <= MI_MAX_SPAN_OBJ_SIZE) {
		size_t req = len > align ? len : align;
		size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
		if (mthresh == 0 || req < mthresh) {
			if (req <= MI_MAX_BIN_OBJ_SIZE) {
				int bin = mi_size_to_bin(req);
				while (bin < MI_BIN_COUNT &&
				       (__minano_bin_strides[bin] & (align - 1UL)) != 0)
					bin++;
				if (bin < MI_BIN_COUNT) {
					mi_heap_t *h = mi_tls_heap();
					if (MI_LIKELY(h != 0 && bin < MI_MAG_BINS &&
					              __atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) == 0)) {
						uint32_t top = h->mag_hdr[bin].top;
						if (MI_LIKELY(top > 0)) {
							top--;
							__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)top, __ATOMIC_RELAXED);
							uintptr_t pa = h->mag_slots[bin][top] ^ h->mag_key;
							void *p = (void *)pa;
							if (MI_UNLIKELY(*mi_slot_tag_cptr(p) != mi_free_tag(pa, h->secret_copy)))
								a_crash();
							*mi_slot_tag_ptr(p) = 0;
							return p;
						}
					}
					return malloc_bin_slow(h, bin, len, 0);
				}
			}
			return __minano_alloc_large_span(mi_tls_heap(), req, 0);
		}
	}

	return __minano_alloc_huge(len, align, 0);
}

void *aligned_alloc(size_t align, size_t len)
{
	return aligned_alloc_internal(align, len, 1);
}

void *__libc_memalign(size_t align, size_t len)
{
	size_t a = sizeof(void *);
	while (a < align && a <= SIZE_MAX / 2)
		a <<= 1;
	if (a < align) {
		errno = ENOMEM;
		return 0;
	}
	return aligned_alloc_internal(a, len, 0);
}

void __malloc_donate(char *start, char *end)
{
	(void)start;
	(void)end;
}
