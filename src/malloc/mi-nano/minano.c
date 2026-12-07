#define _BSD_SOURCE
#include <stdlib.h>
#include <malloc.h>
#include "minano.h"

#define heaps_lock   mi_heaps_lock
#define heaps_unlock mi_heaps_unlock
#define seg_lock     mi_seg_lock
#define seg_unlock   mi_seg_unlock
#define huge_lock    mi_huge_lock
#define huge_unlock  mi_huge_unlock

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

static const uint8_t small_w2bin[MI_SMALL_DIRECT_LEN] = {
	0,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
	16, 16, 17, 17, 18, 18, 19, 19, 20, 20, 21, 21, 22, 22, 23, 23,
	24, 24, 24, 24, 25, 25, 25, 25, 26, 26, 26, 26, 27, 27, 27, 27,
	28, 28, 28, 28, 29, 29, 29, 29, 30, 30, 30, 30, 31, 31, 31, 31
};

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

hidden mi_seg_bmap_root_t *__minano_seg_bmap;
hidden volatile int __minano_heaps_lock[1];
hidden volatile int __minano_seg_lock[1];
hidden volatile int __minano_huge_lock[1];
hidden uint64_t __minano_secret;
hidden int __minano_init_done;
hidden int __minano_perturb;
hidden uint8_t __minano_slow_flags;

hidden mi_segment_t *__minano_all_segs;
hidden mi_segment_t *__minano_free_segs;
hidden size_t __minano_free_seg_cnt;
hidden size_t __minano_warm_seg_cnt;
hidden size_t __minano_heap_warm_segs;
hidden mi_segment_t *__minano_abandoned_segs;

hidden size_t __minano_huge_cur_cnt;
hidden size_t __minano_huge_cur_bytes;
hidden size_t __minano_huge_max_cnt;
hidden size_t __minano_huge_max_bytes;
hidden size_t __minano_sys_max_bytes;
hidden struct mi_tunings __minano_tune;

static mi_heap_t *g_main_heap_ptr;
static int g_main_heap_active;
static mi_heap_t *g_active_heaps;
static mi_heap_t *g_free_heaps;
static mi_huge_t *g_free_huge_nodes;
static uint32_t g_abandoned_free_ops;

#define MI_HUGE_BUCKETS 64
static mi_huge_t *g_huge_buckets[MI_HUGE_BUCKETS];

hidden void __minano_ensure_tune(void)
{
	if (!__minano_tune.init) {
		__minano_tune.trim_threshold = 128 * 1024;
		__minano_tune.top_pad = 128 * 1024;
		__minano_tune.mmap_threshold = MI_MAX_SEG_OBJ_SIZE;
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
	uint64_t s = (uintptr_t)&s ^ UINT64_C(0x9e3779b97f4a7c15);
	if (libc.auxv) {
		for (size_t i = 0; libc.auxv[i]; i += 2) {
			if (libc.auxv[i] == AT_RANDOM && libc.auxv[i + 1]) {
				uint64_t r1, r2;
				memcpy(&r1, (const char *)libc.auxv[i + 1], 8);
				memcpy(&r2, (const char *)libc.auxv[i + 1] + 8, 8);
				s ^= r1 ^ mi_rotl64(r2, 29);
				break;
			}
		}
	}
	s = mi_splitmix64(&s);
	return s ? s : UINT64_C(0xa5a55a5af0f00f0f);
}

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
	/* Prevent THP=[always] from backing a 4 KiB sparse bitmap touch with a 2 MiB page */
	__madvise(bm, bmap_bytes, MADV_NOHUGEPAGE);
	__minano_secret = obtain_secret();
	huge_lock();
	__minano_ensure_tune();
	huge_unlock();
	__atomic_store_n(&__minano_seg_bmap, (mi_seg_bmap_root_t *)bm, __ATOMIC_RELEASE);
	__atomic_store_n(&__minano_init_done, 1, __ATOMIC_RELEASE);
}

static void heap_init_struct(mi_heap_t *h, uintptr_t salt)
{
	memset(h, 0, offsetof(mi_heap_t, mag_slots));
	uint64_t seed = __minano_secret ^ (uintptr_t)h ^ ((uint64_t)salt * UINT64_C(0x9e3779b97f4a7c15));
	h->rng_state = mi_splitmix64(&seed) | UINT64_C(1);
	h->mag_key = (uintptr_t)mi_splitmix64(&h->rng_state);
	h->secret_copy = __minano_secret;
	__atomic_store_n(&h->fast_seg, UINTPTR_MAX, __ATOMIC_RELAXED);
}

static inline void heap_unmark_warm_seg_locked(mi_segment_t *seg)
{
	if (seg->is_warm_empty) {
		seg->is_warm_empty = 0;
		__atomic_sub_fetch(&__minano_heap_warm_segs, 1, __ATOMIC_RELAXED);
	}
}

static inline int heap_try_mark_warm_seg_locked(mi_segment_t *seg)
{
	if (seg->is_warm_empty)
		return 1;
	if (!seg->dirty_slices)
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

static inline uint16_t default_mag_cap(int bin)
{
	return (bin < 16) ? 64u : ((bin < 32) ? 32u : ((bin < 48) ? 16u : 8u));
}

static void heap_link_page_front(mi_heap_t *h, int bin, mi_page_t *page)
{
	mi_page_t *head = h->pages[bin];
	page->prev = 0;
	page->next = head;
	if (head) head->prev = page;
	else h->pages_tail[bin] = page;
	h->pages[bin] = page;
	page->in_bin = 1;
}

static void heap_unlink_page(mi_heap_t *h, int bin, mi_page_t *page)
{
	if (!page->in_bin) return;
	if (page->prev) page->prev->next = page->next;
	else h->pages[bin] = page->next;
	if (page->next) page->next->prev = page->prev;
	else h->pages_tail[bin] = page->prev;
	page->prev = page->next = 0;
	page->in_bin = 0;
}

static inline unsigned max_contiguous_slices(uint32_t m)
{
	if (!m) return 0;
	uint32_t m1 = m & (m >> 1);
	if (!m1) return 1;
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
	if ((cur & (m >> len)) != 0) len += 1;
	return len;
}

static inline void heap_avail_remove_locked(mi_heap_t *h, mi_segment_t *seg)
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

static inline void heap_avail_sync_locked(mi_heap_t *h, mi_segment_t *seg)
{
	unsigned b = max_contiguous_slices(seg->free_slices);
	if (seg->avail_bin == b)
		return;
	heap_avail_remove_locked(h, seg);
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

static inline void heap_avail_promote_locked(mi_heap_t *h, mi_segment_t *seg)
{
	unsigned b = max_contiguous_slices(seg->free_slices);
	if (seg->avail_bin == b && h->avail_bins[b] == seg)
		return;
	heap_avail_remove_locked(h, seg);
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

static void seg_all_add(mi_segment_t *seg)
{
	seg->all_prev = 0;
	seg->all_next = __minano_all_segs;
	if (__minano_all_segs) __minano_all_segs->all_prev = seg;
	__minano_all_segs = seg;
}

static void seg_all_remove(mi_segment_t *seg)
{
	if (seg->all_prev) seg->all_prev->all_next = seg->all_next;
	else __minano_all_segs = seg->all_next;
	if (seg->all_next) seg->all_next->all_prev = seg->all_prev;
	seg->all_prev = seg->all_next = 0;
}

hidden int __minano_seg_bmap_set(uintptr_t seg_addr)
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

static int init_fresh_segment(mi_segment_t *seg, uintptr_t owner)
{
	if (!mi_va_can_be_seg((uintptr_t)seg))
		return -1;
	if (__mprotect((unsigned char *)seg + MI_SEG_GUARD_OFF, MI_SEG_GUARD_LEN, PROT_NONE) != 0 && errno != ENOSYS)
		return -1;
	seg->cookie = (uintptr_t)seg ^ __minano_secret;
	__atomic_store_n(&seg->owner_heap, owner, __ATOMIC_RELAXED);
	seg->avail_prev = seg->avail_next = 0;
	seg->free_slices = 0xFFFFFFFEU;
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

static mi_segment_t *alloc_segment_locked(mi_heap_t *h)
{
	if (!__minano_init_done) {
		__minano_global_init();
		if (!__minano_init_done) return 0;
	}
	if (__minano_free_segs) {
		mi_segment_t *seg = __minano_free_segs;
		__minano_free_segs = seg->next;
		__minano_free_seg_cnt--;
		if (seg->dirty_slices && __atomic_load_n(&__minano_warm_seg_cnt, __ATOMIC_RELAXED) > 0)
			__atomic_sub_fetch(&__minano_warm_seg_cnt, 1, __ATOMIC_RELAXED);
		seg->next = seg->prev = 0;
		seg->avail_prev = seg->avail_next = 0;
		__atomic_store_n(&seg->owner_heap, (uintptr_t)h, __ATOMIC_RELAXED);
		seg->free_slices = 0xFFFFFFFEU;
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
	void *raw = __mmap(0, req, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (raw == MAP_FAILED && count > 1) {
		count = 1;
		req = 2 * MI_SEG_SIZE;
		raw = __mmap(0, req, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	}
	if (raw == MAP_FAILED) return 0;

	uintptr_t u = (uintptr_t)raw;
	uintptr_t aligned = (u + MI_SEG_SIZE - 1UL) & MI_SEG_MASK;
	size_t prefix = aligned - u;
	size_t suffix = (u + req) - (aligned + count * MI_SEG_SIZE);
	if (prefix) __munmap((void *)u, prefix);
	if (suffix) __munmap((void *)(aligned + count * MI_SEG_SIZE), suffix);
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

/* Must be called with seg_lock held so fork() sees consistent h->seg_head */
static void heap_add_segment_locked(mi_heap_t *h, mi_segment_t *seg)
{
	seg->prev = 0;
	seg->next = h->seg_head;
	if (h->seg_head) h->seg_head->prev = seg;
	h->seg_head = seg;
	h->cur_seg = seg;
	h->seg_count++;
	heap_avail_sync_locked(h, seg);
	__atomic_store_n(&h->fast_seg, (uintptr_t)seg, __ATOMIC_RELEASE);
}

static void heap_remove_segment_locked(mi_heap_t *h, mi_segment_t *seg)
{
	heap_avail_remove_locked(h, seg);
	if (seg->prev) seg->prev->next = seg->next;
	else h->seg_head = seg->next;
	if (seg->next) seg->next->prev = seg->prev;
	seg->prev = seg->next = 0;
	if (h->cur_seg == seg)
		h->cur_seg = h->seg_head;
	h->seg_count--;
	uintptr_t expected = (uintptr_t)seg;
	uintptr_t repl = (mi_tls_heap() == h && h->seg_head) ? (uintptr_t)h->seg_head : UINTPTR_MAX;
	__atomic_compare_exchange_n(&h->fast_seg, &expected, repl, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
}

static void purge_seg_slices(mi_segment_t *seg, uint32_t mask, size_t *trimmed_bytes)
{
	while (mask) {
		unsigned s = (unsigned)__builtin_ctz(mask);
		if (__madvise((unsigned char *)seg + ((size_t)s << MI_SLICE_SHIFT), MI_SLICE_SIZE, MADV_DONTNEED) == 0) {
			if (trimmed_bytes)
				*trimmed_bytes += MI_SLICE_SIZE;
		}
		mask &= mask - 1u;
	}
}

static void release_empty_segment(mi_segment_t *seg, int keep_warm)
{
	seg->is_warm_empty = 0;
	if (keep_warm && seg->dirty_slices) {
		seg_lock();
		size_t max_cached = libc.threaded ? MI_GLOBAL_MAX_FREE_SEGS : 2U;
		size_t hwarm = __atomic_load_n(&__minano_heap_warm_segs, __ATOMIC_RELAXED);
		size_t gwarm = __atomic_load_n(&__minano_warm_seg_cnt, __ATOMIC_RELAXED);
		if (__minano_free_seg_cnt < max_cached &&
		    gwarm < MI_GLOBAL_WARM_SEGS &&
		    hwarm + gwarm < MI_GLOBAL_WARM_BUDGET) {
			__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
			seg->free_slices = 0xFFFFFFFEU;
			seg->used_slices = 0;
			seg->abandoned_ops = 0;
			seg->next = __minano_free_segs;
			seg->prev = 0;
			__minano_free_segs = seg;
			__minano_free_seg_cnt++;
			__atomic_add_fetch(&__minano_warm_seg_cnt, 1, __ATOMIC_RELAXED);
			seg_unlock();
			return;
		}
		seg_unlock();
	}

	if (seg->dirty_slices) {
		purge_seg_slices(seg, seg->dirty_slices, 0);
		seg->dirty_slices = 0;
	}

	int do_unmap = 0;
	seg_lock();
	size_t max_cached = libc.threaded ? MI_GLOBAL_MAX_FREE_SEGS : 2U;
	if (__minano_free_seg_cnt < max_cached) {
		__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
		seg->free_slices = 0xFFFFFFFEU;
		seg->used_slices = 0;
		seg->abandoned_ops = 0;
		seg->next = __minano_free_segs;
		seg->prev = 0;
		__minano_free_segs = seg;
		__minano_free_seg_cnt++;
	} else {
		mi_seg_bmap_clear((uintptr_t)seg);
		seg_all_remove(seg);
		do_unmap = 1;
	}
	seg_unlock();

	if (do_unmap)
		__munmap(seg, MI_SEG_SIZE);
}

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

static inline mi_segment_t *heap_find_avail_seg_locked(mi_heap_t *h, unsigned k, int *out_s)
{
	mi_segment_t *seg = h->cur_seg;
	if (!seg || seg->avail_bin < k) {
		uint32_t eligible = h->avail_mask & (~0U << k);
		if (!eligible)
			return 0;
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

static void segment_release_page_slices(mi_segment_t *seg, mi_page_t *page)
{
	size_t s = (size_t)(page - seg->pages);
	unsigned k = page->slice_cnt;
	uint32_t mask = mi_slice_range_mask((unsigned)s, k);

	seg->free_slices |= mask;
	seg->used_slices -= k;
	uintptr_t oh = __atomic_load_n(&seg->owner_heap, __ATOMIC_RELAXED);
	if (oh > MI_OWNER_ABANDONED)
		heap_avail_sync_locked((mi_heap_t *)oh, seg);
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

/* Drain out-of-band wait-free xfree_bmap into page->free without remote payload chasing */
static __attribute__((__noinline__)) uint32_t page_collect_xthread(mi_page_t *page)
{
	mi_bmap_t sum = __atomic_exchange_n(&page->xfree_summary, 0, __ATOMIC_ACQUIRE);
	if (!sum) return 0;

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
			if (!m) continue;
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

static int page_drain_and_can_release(mi_page_t *page)
{
	for (;;) {
		page_collect_xthread(page);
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

static void free_owner_empty_page(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page);

static void retire_or_relink_bin_page(mi_heap_t *h, mi_page_t *p)
{
	if (p->free || p->bump_cur < p->bump_end) {
		heap_link_page_front(h, p->bin, p);
		return;
	}
	__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_SEQ_CST);
	if (MI_UNLIKELY(__atomic_load_n(&p->xfree_summary, __ATOMIC_SEQ_CST) != 0)) {
		uint32_t exp = MI_XFREE_FULL;
		if (__atomic_compare_exchange_n(&p->xfree_state, &exp, MI_XFREE_NORMAL,
				0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
			page_collect_xthread(p);
			if (p->free)
				heap_link_page_front(h, p->bin, p);
			else
				__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_SEQ_CST);
		}
	}
}

static void detach_queued_bin_page(mi_heap_t *h, mi_page_t *target)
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
		page_collect_xthread(p);
		retire_or_relink_bin_page(h, p);
	}
}

static void drain_delayed_xfree(mi_heap_t *h)
{
	mi_page_t *list = __atomic_exchange_n(&h->delayed_xfree, 0, __ATOMIC_ACQUIRE);
	while (list) {
		mi_page_t *p = list;
		list = p->xfree_next;
		p->xfree_next = 0;
		__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_SEQ_CST);
		page_collect_xthread(p);
		if (MI_UNLIKELY(__atomic_load_n(&p->used, __ATOMIC_RELAXED) == 0)) {
			mi_segment_t *seg = (mi_segment_t *)((uintptr_t)p & MI_SEG_MASK);
			heap_link_page_front(h, p->bin, p);
			free_owner_empty_page(h, seg, p);
		} else {
			retire_or_relink_bin_page(h, p);
		}
	}
}

static int drain_heap_xfree_spans_locked(mi_heap_t *h)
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
		if (page_drain_and_can_release(p)) {
			mi_segment_t *seg = (mi_segment_t *)((uintptr_t)p & MI_SEG_MASK);
			segment_release_page_slices(seg, p);
			released = 1;
		}
	}
	return released;
}

static void detach_queued_span_locked(mi_heap_t *h, mi_page_t *target)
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
		if (page_drain_and_can_release(p)) {
			mi_segment_t *seg = (mi_segment_t *)((uintptr_t)p & MI_SEG_MASK);
			segment_release_page_slices(seg, p);
		}
	}
}

static mi_segment_t *sweep_abandoned_seg_locked(mi_segment_t *seg, int purge_dirty, size_t *trimmed_bytes)
{
	for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
		if (seg->free_slices & (1U << s)) {
			s++;
			continue;
		}
		mi_page_t *page = &seg->pages[s];
		unsigned k = page->slice_cnt ? page->slice_cnt : 1;
		if (page_drain_and_can_release(page))
			segment_release_page_slices(seg, page);
		s += k;
	}
	if (seg->used_slices == 0) {
		if (seg->prev) seg->prev->next = seg->next;
		else __minano_abandoned_segs = seg->next;
		if (seg->next) seg->next->prev = seg->prev;
		seg->prev = seg->next = 0;
		__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
		return seg;
	}
	if (purge_dirty) {
		uint32_t pmask = seg->free_slices & seg->dirty_slices;
		if (pmask) {
			purge_seg_slices(seg, pmask, trimmed_bytes);
			seg->dirty_slices &= ~pmask;
		}
	}
	return 0;
}

hidden void __minano_reclaim_abandoned(mi_heap_t *adopt_heap, int purge_dirty, size_t *trimmed_bytes)
{
	if (adopt_heap)
		LOCK(adopt_heap->slice_lock);
	mi_segment_t *to_free = 0;
	seg_lock();
	mi_segment_t *seg = __minano_abandoned_segs;
	while (seg) {
		mi_segment_t *next_seg = seg->next;
		mi_segment_t *empty_seg = sweep_abandoned_seg_locked(seg, purge_dirty, trimmed_bytes);
		if (empty_seg) {
			empty_seg->next = to_free;
			to_free = empty_seg;
		} else if (adopt_heap) {
			if (seg->prev) seg->prev->next = seg->next;
			else __minano_abandoned_segs = seg->next;
			if (seg->next) seg->next->prev = seg->prev;
			seg->prev = seg->next = 0;

			__atomic_store_n(&seg->owner_heap, (uintptr_t)adopt_heap, __ATOMIC_RELEASE);
			seg->abandoned_ops = 0;
			seg->is_warm_empty = 0;
			seg->avail_prev = seg->avail_next = 0;
			seg->avail_bin = 0;
			for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
				if (seg->free_slices & (1U << s)) {
					s++;
					continue;
				}
				mi_page_t *p = &seg->pages[s];
				unsigned k = p->slice_cnt ? p->slice_cnt : 1;
				p->xfree_next = 0;
				if (page_drain_and_can_release(p)) {
					segment_release_page_slices(seg, p);
				} else if (p->bin < MI_BIN_COUNT) {
					if (p->free || p->bump_cur < p->bump_end) {
						__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
						__atomic_store_n(&p->owner_heap, (uintptr_t)adopt_heap, __ATOMIC_SEQ_CST);
						heap_link_page_front(adopt_heap, p->bin, p);
					} else {
						__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_RELAXED);
						__atomic_store_n(&p->owner_heap, (uintptr_t)adopt_heap, __ATOMIC_SEQ_CST);
						if (MI_UNLIKELY(__atomic_load_n(&p->xfree_summary, __ATOMIC_SEQ_CST) != 0))
							retire_or_relink_bin_page(adopt_heap, p);
					}
				} else {
					__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_RELAXED);
					__atomic_store_n(&p->owner_heap, (uintptr_t)adopt_heap, __ATOMIC_SEQ_CST);
					if (MI_UNLIKELY(__atomic_load_n(&p->xfree_summary, __ATOMIC_SEQ_CST) != 0)) {
						uint32_t exp = MI_XFREE_FULL;
						if (__atomic_compare_exchange_n(&p->xfree_state, &exp, MI_XFREE_NORMAL,
								0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED) &&
						    page_drain_and_can_release(p)) {
							segment_release_page_slices(seg, p);
						}
					}
				}
				s += k;
			}
			if (seg->used_slices == 0) {
				heap_avail_remove_locked(adopt_heap, seg);
				__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
				seg->next = to_free;
				to_free = seg;
				seg = next_seg;
				continue;
			}
			heap_add_segment_locked(adopt_heap, seg);
			break;
		}
		seg = next_seg;
	}
	seg_unlock();
	if (adopt_heap)
		UNLOCK(adopt_heap->slice_lock);

	while (to_free) {
		mi_segment_t *nxt = to_free->next;
		to_free->next = 0;
		if (trimmed_bytes && to_free->dirty_slices)
			*trimmed_bytes += (size_t)__builtin_popcount(to_free->dirty_slices) * MI_SLICE_SIZE;
		release_empty_segment(to_free, 0);
		to_free = nxt;
	}
}

static __attribute__((__noinline__)) mi_page_t *alloc_fresh_page(mi_heap_t *h, int bin)
{
	unsigned k = bin_slice_cnt[bin];
	mi_segment_t *seg = 0;
	int s = -1;

	LOCK(h->slice_lock);
	seg = heap_find_avail_seg_locked(h, k, &s);

	if (!seg && __atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0) {
		if (drain_heap_xfree_spans_locked(h))
			seg = heap_find_avail_seg_locked(h, k, &s);
	}

	if (!seg && __atomic_load_n(&__minano_abandoned_segs, __ATOMIC_RELAXED)) {
		UNLOCK(h->slice_lock);
		__minano_reclaim_abandoned(h, 0, 0);
		if (h->pages[bin] && (h->pages[bin]->free || h->pages[bin]->bump_cur < h->pages[bin]->bump_end))
			return h->pages[bin];
		LOCK(h->slice_lock);
		if (__atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0)
			drain_heap_xfree_spans_locked(h);
		seg = heap_find_avail_seg_locked(h, k, &s);
	}

	if (!seg) {
		seg_lock();
		seg = alloc_segment_locked(h);
		if (seg)
			heap_add_segment_locked(h, seg);
		seg_unlock();
		if (!seg) {
			UNLOCK(h->slice_lock);
			return 0;
		}
		s = find_contiguous_slices(seg->free_slices, k);
		if (s <= 0) {
			UNLOCK(h->slice_lock);
			return 0;
		}
	}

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
	heap_unmark_warm_seg_locked(seg);
	seg->dirty_slices |= mask;
	seg->used_slices += k;
	seg->free_slices &= ~mask;
	heap_avail_sync_locked(h, seg);
	UNLOCK(h->slice_lock);

	heap_link_page_front(h, bin, page);
	return page;
}

static void clear_dirty_page_range(unsigned char *p, size_t n)
{
	typedef uint64_t __attribute__((__may_alias__)) u64a_t;
	const size_t pagesz = 4096UL;
	if (n < pagesz) {
		memset(p, 0, n);
		return;
	}
	unsigned char *pp = p + n;
	size_t i = (uintptr_t)pp & (pagesz - 1UL);
	for (;;) {
		if (i)
			pp = memset(pp - i, 0, i);
		if ((size_t)(pp - p) < pagesz) {
			if (pp > p)
				memset(p, 0, (size_t)(pp - p));
			return;
		}
		for (i = pagesz; i; i -= 2 * sizeof(u64a_t), pp -= 2 * sizeof(u64a_t)) {
			if (((const u64a_t *)pp)[-1] | ((const u64a_t *)pp)[-2])
				break;
		}
	}
}

static void clear_dirty_span(unsigned char *base, size_t req_n, uint32_t old_dirty, unsigned s, unsigned k)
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
		clear_dirty_page_range(base + off, chunk);
	}
}

static mi_heap_t *alloc_heap_struct_locked(uintptr_t salt)
{
	mi_heap_t *h;
	if (g_free_heaps) {
		h = g_free_heaps;
		g_free_heaps = h->next_heap;
	} else {
		size_t alloc_sz = (sizeof(mi_heap_t) + 4095UL) & ~4095UL;
		void *mem = __mmap(0, alloc_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (mem == MAP_FAILED) return 0;
		h = (mi_heap_t *)mem;
	}
	heap_init_struct(h, salt);
	if (!g_main_heap_ptr && !libc.threaded) {
		g_main_heap_ptr = h;
		g_main_heap_active = 1;
	}
	h->prev_heap = 0;
	h->next_heap = g_active_heaps;
	if (g_active_heaps) g_active_heaps->prev_heap = h;
	g_active_heaps = h;
	return h;
}

static __attribute__((__noinline__)) mi_heap_t *get_or_init_heap(void)
{
	struct pthread *self = __pthread_self();
	if (MI_UNLIKELY(!self))
		return 0;

	mi_heap_t *h = (mi_heap_t *)self->malloc_tls;
	if (h) return h;

	heaps_lock();
	seg_lock();
	if (!__minano_init_done) {
		__minano_global_init();
		if (!__minano_init_done) {
			seg_unlock();
			heaps_unlock();
			return 0;
		}
	}
	seg_unlock();

	if (!libc.threaded && g_main_heap_active && g_main_heap_ptr) {
		h = g_main_heap_ptr;
	} else {
		h = alloc_heap_struct_locked((uintptr_t)self);
	}
	if (h)
		self->malloc_tls = h;
	heaps_unlock();
	return h;
}

static inline size_t huge_hash(uintptr_t ptr)
{
	return (size_t)(((ptr >> 12) * UINT64_C(0x9e3779b97f4a7c15)) >> 58);
}

static mi_huge_t *alloc_huge_node_locked(void)
{
	if (!g_free_huge_nodes) {
		void *pg = __mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (pg == MAP_FAILED) return 0;
		size_t cnt = 4096 / sizeof(mi_huge_t);
		mi_huge_t *arr = (mi_huge_t *)pg;
		for (size_t i = 0; i < cnt; i++) {
			arr[i].next = g_free_huge_nodes;
			g_free_huge_nodes = &arr[i];
		}
	}
	mi_huge_t *n = g_free_huge_nodes;
	g_free_huge_nodes = n->next;
	memset(n, 0, sizeof(*n));
	return n;
}

static mi_huge_t *find_huge_locked(uintptr_t ptr)
{
	size_t b = huge_hash(ptr);
	for (mi_huge_t *cur = g_huge_buckets[b]; cur; cur = cur->next) {
		if (cur->user_ptr == ptr) {
			if (MI_UNLIKELY(cur->cookie != (ptr ^ __minano_secret)))
				a_crash();
			return cur;
		}
	}
	return 0;
}

static void insert_huge_locked(mi_huge_t *n)
{
	size_t b = huge_hash(n->user_ptr);
	n->prev = 0;
	n->next = g_huge_buckets[b];
	if (g_huge_buckets[b]) g_huge_buckets[b]->prev = n;
	g_huge_buckets[b] = n;
}

static void remove_huge_locked(mi_huge_t *n)
{
	size_t b = huge_hash(n->user_ptr);
	if (n->prev) n->prev->next = n->next;
	else g_huge_buckets[b] = n->next;
	if (n->next) n->next->prev = n->prev;
	n->next = g_free_huge_nodes;
	g_free_huge_nodes = n;
}

static __attribute__((__noinline__)) void *alloc_huge(size_t len, size_t align, int zero_req)
{
#if MI_PTR_64
	const size_t max_align = (size_t)1 << 46;
#else
	const size_t max_align = SIZE_MAX >> 2;
#endif
	if (len >= SIZE_MAX / 2 - 4096 || align > max_align) {
		errno = ENOMEM;
		return 0;
	}
	if (!__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE)) {
		seg_lock();
		__minano_global_init();
		seg_unlock();
	}
	size_t req_len = len ? len : 1;
	size_t map_len = (req_len + 4095UL) & ~4095UL;
	if (align < 4096UL) align = 4096UL;
	if (map_len > SIZE_MAX - align) {
		errno = ENOMEM;
		return 0;
	}

	uintptr_t aligned_addr;
	if (align <= 4096UL) {
		void *raw = __mmap(0, map_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (raw == MAP_FAILED) return 0;
		aligned_addr = (uintptr_t)raw;
	} else {
		size_t over = map_len + align;
		void *raw = __mmap(0, over, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (raw == MAP_FAILED) return 0;
		uintptr_t u = (uintptr_t)raw;
		aligned_addr = (u + align - 1UL) & ~(align - 1UL);
		size_t prefix = aligned_addr - u;
		size_t suffix = (u + over) - (aligned_addr + map_len);
		if (prefix) __munmap((void *)u, prefix);
		if (suffix) __munmap((void *)(aligned_addr + map_len), suffix);
	}

	huge_lock();
	mi_huge_t *node = alloc_huge_node_locked();
	if (!node) {
		huge_unlock();
		__munmap((void *)aligned_addr, map_len);
		return 0;
	}
	node->user_ptr = aligned_addr;
	node->user_size = len;
	node->map_base = aligned_addr;
	node->map_size = map_len;
	node->cookie = aligned_addr ^ __minano_secret;
	insert_huge_locked(node);

	__minano_huge_cur_cnt++;
	__minano_huge_cur_bytes += map_len;
	if (__minano_huge_cur_cnt > __minano_huge_max_cnt)
		__minano_huge_max_cnt = __minano_huge_cur_cnt;
	if (__minano_huge_cur_bytes > __minano_huge_max_bytes)
		__minano_huge_max_bytes = __minano_huge_cur_bytes;
	huge_unlock();

	int pb = __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED);
	if (pb && !zero_req && len)
		memset((void *)aligned_addr, (unsigned char)(pb ^ 0xff), len);
	return (void *)aligned_addr;
}

static inline void pop_one_page_free_unchecked_tag(mi_page_t *page, void *p)
{
	uint64_t raw = mi_dec_slot_raw(*(const uint64_t *)p, p, page->xor_key);
	uint32_t idx = (uint32_t)(uint16_t)raw;
	uintptr_t next = mi_dec_slot_next(raw, p);
	if (MI_UNLIKELY(idx >= page->capacity ||
	                (next && (((next - page->data_start) >= page->data_len) | (next & 15UL)))))
		a_crash();
	mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);
	if (MI_UNLIKELY(page->owner_bmap[idx >> MI_BMAP_SHIFT] & bit))
		a_crash();
	page->owner_bmap[idx >> MI_BMAP_SHIFT] |= bit;
	page->free = (void *)next;
	__atomic_store_n(&page->used, __atomic_load_n(&page->used, __ATOMIC_RELAXED) + 1U, __ATOMIC_RELAXED);
}

static inline void pop_one_page_free(mi_page_t *page, void *p, uint64_t secret)
{
	if (MI_UNLIKELY(*mi_slot_tag_cptr(p) != mi_free_tag((uintptr_t)p, secret)))
		a_crash();
	pop_one_page_free_unchecked_tag(page, p);
}

static __attribute__((__noinline__)) void *refill_mag_from_page_free(mi_heap_t *h, int bin, mi_page_t *page)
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
	if (stride <= 4096UL)
		memset(p, 0, stride);
	else
		clear_dirty_page_range((unsigned char *)p, stride);
}

static __attribute__((__noinline__)) void *malloc_perturb_tail(void *p, size_t n)
{
	int pb = __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED);
	if (pb && p && n)
		memset(p, (unsigned char)(pb ^ 0xff), n);
	return p;
}

static void *alloc_from_ready_page(mi_heap_t *h, int bin, mi_page_t *p, size_t req_n, int zero_req, int use_mag)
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
			return malloc_perturb_tail(ret, req_n);
		return ret;
	}

	ret = (void *)p->bump_cur;
	uint32_t idx = p->bump_idx++;
	p->bump_cur += stride;
	__atomic_store_n(&p->used, __atomic_load_n(&p->used, __ATOMIC_RELAXED) + 1U, __ATOMIC_RELAXED);
	p->owner_bmap[idx >> MI_BMAP_SHIFT] |= (MI_BMAP_ONE << (idx & MI_BMAP_MASK));
	if (zero_req) {
		if (!p->is_zero)
			zero_bin_slot(ret, stride);
		return ret;
	}
	if (!p->is_zero)
		*mi_slot_tag_ptr(ret) = 0;
	if (MI_UNLIKELY(__atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0))
		return malloc_perturb_tail(ret, req_n);
	return ret;
}

static inline void check_heap_pending_trim(mi_heap_t *h)
{
	if (MI_UNLIKELY(__atomic_load_n(&h->need_trim, __ATOMIC_RELAXED) != 0)) {
		__atomic_store_n(&h->need_trim, 0, __ATOMIC_RELAXED);
		__minano_trim_heap_pages(h, 0);
	}
}

static __attribute__((__noinline__)) void *alloc_large_span(mi_heap_t *h, size_t req_n, int zero_req)
{
	if (!h) {
		h = get_or_init_heap();
		if (MI_UNLIKELY(!h))
			return alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);
	}
	check_heap_pending_trim(h);

	size_t eff_n = req_n ? req_n : 1UL;
	unsigned k = (unsigned)((eff_n + MI_SLICE_SIZE - 1UL) >> MI_SLICE_SHIFT);
	if (k > MI_MAX_SPAN_SLICES)
		return alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);

	mi_segment_t *seg = 0;
	int s = -1;

	LOCK(h->slice_lock);
	seg = heap_find_avail_seg_locked(h, k, &s);

	if (!seg && __atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0) {
		if (drain_heap_xfree_spans_locked(h))
			seg = heap_find_avail_seg_locked(h, k, &s);
	}

	if (!seg && __atomic_load_n(&__minano_abandoned_segs, __ATOMIC_RELAXED)) {
		UNLOCK(h->slice_lock);
		__minano_reclaim_abandoned(h, 0, 0);
		LOCK(h->slice_lock);
		if (__atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0)
			drain_heap_xfree_spans_locked(h);
		seg = heap_find_avail_seg_locked(h, k, &s);
	}

	if (!seg) {
		seg_lock();
		seg = alloc_segment_locked(h);
		if (seg)
			heap_add_segment_locked(h, seg);
		seg_unlock();
		if (!seg) {
			UNLOCK(h->slice_lock);
			return alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);
		}
		s = find_contiguous_slices(seg->free_slices, k);
		if (s <= 0) {
			UNLOCK(h->slice_lock);
			return alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);
		}
	}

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
	heap_unmark_warm_seg_locked(seg);
	seg->dirty_slices |= mask;
	seg->used_slices += k;
	seg->free_slices &= ~mask;
	heap_avail_sync_locked(h, seg);
	UNLOCK(h->slice_lock);

	void *ret = (void *)dstart;
	if (zero_req) {
		if (!fresh_zero)
			clear_dirty_span((unsigned char *)ret, span_bytes, old_dirty, (unsigned)s, k);
		return ret;
	}
	if (!fresh_zero)
		*mi_slot_tag_ptr(ret) = 0;
	if (MI_UNLIKELY(__atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0))
		return malloc_perturb_tail(ret, req_n);
	return ret;
}

static __attribute__((__noinline__)) void *malloc_bin_slow(mi_heap_t *h, int bin, size_t req_n, int zero_req)
{
	if (!h) {
		h = get_or_init_heap();
		if (MI_UNLIKELY(!h))
			return alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);
	}
	check_heap_pending_trim(h);

	if (MI_UNLIKELY(__atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) != 0)) {
		size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
		if (mthresh > 0 && mthresh <= MI_MAX_BIN_OBJ_SIZE && req_n >= mthresh)
			return alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);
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
				return malloc_perturb_tail(p, req_n);
			return p;
		}
	}

	for (;;) {
		mi_page_t *head = h->pages[bin];
		if (head) {
			if (MI_LIKELY(head->free || head->bump_cur < head->bump_end))
				return alloc_from_ready_page(h, bin, head, req_n, zero_req, use_mag);
			page_collect_xthread(head);
			if (head->free)
				return alloc_from_ready_page(h, bin, head, req_n, zero_req, use_mag);

			heap_unlink_page(h, bin, head);
			__atomic_store_n(&head->xfree_state, MI_XFREE_FULL, __ATOMIC_SEQ_CST);
			if (MI_UNLIKELY(__atomic_load_n(&head->xfree_summary, __ATOMIC_SEQ_CST) != 0)) {
				uint32_t exp = MI_XFREE_FULL;
				if (__atomic_compare_exchange_n(&head->xfree_state, &exp, MI_XFREE_NORMAL,
						0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
					page_collect_xthread(head);
					if (head->free) {
						heap_link_page_front(h, bin, head);
						return alloc_from_ready_page(h, bin, head, req_n, zero_req, use_mag);
					}
					__atomic_store_n(&head->xfree_state, MI_XFREE_FULL, __ATOMIC_SEQ_CST);
				}
			}
			continue;
		}
		if (__atomic_load_n(&h->delayed_xfree, __ATOMIC_ACQUIRE) != 0) {
			drain_delayed_xfree(h);
			if (h->pages[bin])
				continue;
		}
		break;
	}

	mi_page_t *fresh = alloc_fresh_page(h, bin);
	if (!fresh) {
		errno = ENOMEM;
		return 0;
	}
	return alloc_from_ready_page(h, bin, fresh, req_n, zero_req, use_mag);
}

static __attribute__((__noinline__)) void *malloc_large_or_init(mi_heap_t *h, size_t n, int zero_req)
{
	if (MI_UNLIKELY(n >= SIZE_MAX / 2 - 4096)) {
		errno = ENOMEM;
		return 0;
	}
	size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
	if (n > MI_MAX_SPAN_OBJ_SIZE || (mthresh > 0 && mthresh < MI_MAX_SPAN_OBJ_SIZE && n >= mthresh))
		return alloc_huge(n, MI_ALIGN_UNIT, zero_req);
	if (n > MI_MAX_BIN_OBJ_SIZE)
		return alloc_large_span(h, n, zero_req);
	return malloc_bin_slow(h, mi_size_to_bin(n), n, zero_req);
}

void *__libc_malloc_impl(size_t n)
{
	mi_heap_t *h = mi_tls_heap();
	if (MI_LIKELY(h != 0)) {
		int bin;
		if (MI_LIKELY(n <= MI_SMALL_DIRECT_MAX)) {
			bin = small_w2bin[(n + 15UL) >> 4];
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
	if (stride <= 4096UL)
		return memset(p, 0, stride);
	clear_dirty_page_range((unsigned char *)p, stride);
	return p;
}

hidden void *__libc_calloc_impl(size_t n)
{
	mi_heap_t *h = mi_tls_heap();
	if (MI_LIKELY(h != 0 && n <= MI_MED_DIRECT_MAX)) {
		int bin = (n <= MI_SMALL_DIRECT_MAX)
			? small_w2bin[(n + 15UL) >> 4]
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

static void reclaim_abandoned_seg_hint(uintptr_t seg_addr)
{
	mi_segment_t *empty_seg = 0;
	seg_lock();
	if (mi_seg_bmap_test(seg_addr)) {
		mi_segment_t *seg = (mi_segment_t *)seg_addr;
		if (__atomic_load_n(&seg->owner_heap, __ATOMIC_RELAXED) == MI_OWNER_ABANDONED)
			empty_seg = sweep_abandoned_seg_locked(seg, 1, 0);
	}
	seg_unlock();
	if (empty_seg)
		release_empty_segment(empty_seg, 0);
}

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

static inline void check_no_concurrent_xfree(mi_page_t *page, uint32_t w, mi_bmap_t bit)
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

static void xfree_publish_slot(mi_page_t *page, void *p, uint32_t word_idx, mi_bmap_t bit)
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
			if (aops >= 32 || aops >= __atomic_load_n(&page->used, __ATOMIC_RELAXED)) {
				__atomic_store_n(&seg->abandoned_ops, 0, __ATOMIC_RELAXED);
				need_hint = 1;
			}
		}
	}

	__atomic_sub_fetch(&page->xfree_inflight, 1, __ATOMIC_RELEASE);

	if (MI_UNLIKELY(need_hint)) {
		reclaim_abandoned_seg_hint(seg_addr);
	} else if (MI_UNLIKELY(was_abandoned)) {
		uint32_t ops = __atomic_fetch_add(&g_abandoned_free_ops, 1U, __ATOMIC_RELAXED) + 1U;
		if (ops >= 64) {
			__atomic_store_n(&g_abandoned_free_ops, 0, __ATOMIC_RELAXED);
			__minano_reclaim_abandoned(0, 1, 0);
		}
	}
}

static mi_segment_t *detach_excess_empty_seg_locked(mi_heap_t *h, mi_segment_t *seg)
{
	if (seg->used_slices != 0)
		return 0;
	unsigned empty_total = 0;
	for (mi_segment_t *cur = h->avail_bins[MI_MAX_SPAN_SLICES]; cur; cur = cur->avail_next) {
		if (cur->used_slices == 0 && ++empty_total > MI_HEAP_WARM_EMPTY_SEGS)
			break;
	}
	if (empty_total <= MI_HEAP_WARM_EMPTY_SEGS && heap_try_mark_warm_seg_locked(seg)) {
		heap_avail_promote_locked(h, seg);
		h->cur_seg = seg;
		if (seg != h->seg_head) {
			seg_lock();
			if (seg->prev) seg->prev->next = seg->next;
			if (seg->next) seg->next->prev = seg->prev;
			seg->prev = 0;
			seg->next = h->seg_head;
			if (h->seg_head) h->seg_head->prev = seg;
			h->seg_head = seg;
			seg_unlock();
		}
		return 0;
	}
	heap_unmark_warm_seg_locked(seg);
	seg_lock();
	heap_remove_segment_locked(h, seg);
	seg_unlock();
	return seg;
}

static void free_owner_empty_page(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page)
{
	int bin = page->bin;
	if (h->pages[bin] == page && !page->next)
		return;
	LOCK(h->slice_lock);
	if (!page_drain_and_can_release(page)) {
		UNLOCK(h->slice_lock);
		return;
	}
	detach_queued_bin_page(h, page);
	heap_unlink_page(h, bin, page);
	segment_release_page_slices(seg, page);
	mi_segment_t *rel_seg = detach_excess_empty_seg_locked(h, seg);
	UNLOCK(h->slice_lock);
	if (rel_seg)
		release_empty_segment(rel_seg, 1);
}

static void return_slot_to_page(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page, void *p, uint32_t idx, int already_tagged)
{
	uintptr_t owner = __atomic_load_n(&page->owner_heap, __ATOMIC_ACQUIRE);
	if (MI_UNLIKELY(owner == MI_OWNER_FREE))
		a_crash();

	uint32_t w = idx >> MI_BMAP_SHIFT;
	mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);

	if (h && (uintptr_t)h == owner) {
		if (MI_UNLIKELY(page->bin == MI_BIN_LARGE_SPAN)) {
			LOCK(h->slice_lock);
			if (MI_UNLIKELY(!(page->owner_bmap[w] & bit)))
				a_crash();
			__atomic_store_n(&page->owner_bmap[w], page->owner_bmap[w] & ~bit, __ATOMIC_RELEASE);
			if (libc.threaded)
				__atomic_thread_fence(__ATOMIC_SEQ_CST);
			check_no_concurrent_xfree(page, w, bit);
			__atomic_store_n(&page->used, 0U, __ATOMIC_RELAXED);
			mi_segment_t *rel_seg = 0;
			if (page_drain_and_can_release(page)) {
				detach_queued_span_locked(h, page);
				segment_release_page_slices(seg, page);
				rel_seg = detach_excess_empty_seg_locked(h, seg);
			}
			UNLOCK(h->slice_lock);
			if (rel_seg)
				release_empty_segment(rel_seg, 1);
			return;
		}
		if (MI_UNLIKELY(!(page->owner_bmap[w] & bit)))
			a_crash();
		__atomic_store_n(&page->owner_bmap[w], page->owner_bmap[w] & ~bit, __ATOMIC_RELEASE);
		if (!already_tagged) {
			if (libc.threaded)
				__atomic_thread_fence(__ATOMIC_SEQ_CST);
			check_no_concurrent_xfree(page, w, bit);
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
		if (page != h->pages[page->bin]) {
			if (rem_used > 0 && __atomic_load_n(&page->xfree_summary, __ATOMIC_RELAXED) != 0)
				page_collect_xthread(page);
			if (MI_UNLIKELY(__atomic_load_n(&page->used, __ATOMIC_RELAXED) == 0)) {
				if (!page->in_bin) {
					uint32_t exp = MI_XFREE_FULL;
					if (__atomic_compare_exchange_n(&page->xfree_state, &exp, MI_XFREE_NORMAL,
							0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED))
						heap_link_page_front(h, page->bin, page);
				}
				free_owner_empty_page(h, seg, page);
				return;
			}
			if (page->in_bin) {
				if (was_empty_free) {
					int bin = page->bin;
					heap_unlink_page(h, bin, page);
					heap_link_page_front(h, bin, page);
				}
			} else {
				uint32_t exp = MI_XFREE_FULL;
				if (__atomic_compare_exchange_n(&page->xfree_state, &exp, MI_XFREE_NORMAL,
						0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED))
					heap_link_page_front(h, page->bin, page);
			}
		}
		return;
	}

	xfree_publish_slot(page, p, w, bit);
}

static __attribute__((__noinline__)) void flush_mag_entries(mi_heap_t *h, int bin, uint32_t keep)
{
	uintptr_t *slots = h->mag_slots[bin];
	uint32_t top = h->mag_hdr[bin].top;
	uintptr_t mkey = h->mag_key;
	uint64_t secret = h->secret_copy;

	while (top > keep) {
		--top;
		__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)top, __ATOMIC_RELAXED);
		__atomic_signal_fence(__ATOMIC_RELEASE);
		uintptr_t pa = slots[top] ^ mkey;
		void *p = (void *)pa;
		if (MI_UNLIKELY(*mi_slot_tag_cptr(p) != mi_free_tag(pa, secret)))
			a_crash();

		mi_segment_t *seg = (mi_segment_t *)(pa & MI_SEG_MASK);
		size_t slice_idx = (pa & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
		mi_page_t *page = &seg->pages[slice_idx];
		page -= __atomic_load_n(&page->lead_offset, __ATOMIC_RELAXED);

		uint64_t rel = pa - page->data_start;
		uint32_t idx = (uint32_t)(mi_rotr64(rel, page->shift) * page->inv64_odd);
		return_slot_to_page(h, seg, page, p, idx, 1);
	}
}

static __attribute__((__noinline__)) void free_non_seg(void *p)
{
	uintptr_t v = (uintptr_t)p;
	if ((v & 4095UL) != 0 || !__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		a_crash();

	huge_lock();
	mi_huge_t *node = find_huge_locked(v);
	if (!node) {
		huge_unlock();
		a_crash();
	}
	uintptr_t mbase = node->map_base;
	size_t msize = node->map_size;
	if (__minano_huge_cur_cnt > 0) __minano_huge_cur_cnt--;
	__minano_huge_cur_bytes = __minano_huge_cur_bytes >= msize ? __minano_huge_cur_bytes - msize : 0;
	remove_huge_locked(node);
	huge_unlock();

	int saved = errno;
	__munmap((void *)mbase, msize);
	errno = saved;
}

static __attribute__((__noinline__)) void free_local_slow(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page, void *p, uint32_t idx, uintptr_t tag)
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
			check_no_concurrent_xfree(page, w, bit);
			flush_mag_entries(h, bin, cap >> 1);
			uint32_t top = h->mag_hdr[bin].top;
			h->mag_slots[bin][top] = (uintptr_t)p ^ h->mag_key;
			__atomic_store_n(&h->mag_hdr[bin].top, (uint16_t)(top + 1), __ATOMIC_RELAXED);
			check_heap_pending_trim(h);
			return;
		}
	}

	if (pb)
		store_slot_tag_ordered(p, tag);
	return_slot_to_page(h, seg, page, p, idx, pb ? 1 : 0);
	check_heap_pending_trim(h);
}

static __attribute__((__noinline__)) void free_no_tls_slow(void *p)
{
	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & 15UL) != 0))
		a_crash();

	if (!mi_seg_bmap_test(v)) {
		free_non_seg(p);
		return;
	}

	mi_segment_t *seg = (mi_segment_t *)(v & MI_SEG_MASK);
	size_t slice_idx = (v & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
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

	mi_heap_t *h = get_or_init_heap();
	uint64_t secret = h ? h->secret_copy : __minano_secret;
	uintptr_t tag = mi_free_tag(v, secret);
	if (MI_UNLIKELY(__atomic_load_n(mi_slot_tag_cptr(p), __ATOMIC_ACQUIRE) == tag))
		a_crash();

	if (h && __atomic_load_n(&page->owner_heap, __ATOMIC_ACQUIRE) == (uintptr_t)h) {
		free_local_slow(h, seg, page, p, (uint32_t)idx, tag);
		return;
	}

	xfree_publish_slot(page, p, w, bit);
	if (h)
		check_heap_pending_trim(h);
}

void __libc_free(void *p)
{
	if (!p) return;

	mi_heap_t *h = mi_tls_heap();
	if (MI_UNLIKELY(!h)) {
		free_no_tls_slow(p);
		return;
	}

	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & 15UL) != 0))
		a_crash();

	uintptr_t seg_base = v & MI_SEG_MASK;
	mi_segment_t *seg = (mi_segment_t *)seg_base;
	int is_local = 1;
	if (MI_UNLIKELY(seg_base != __atomic_load_n(&h->fast_seg, __ATOMIC_ACQUIRE))) {
		if (MI_UNLIKELY(!mi_seg_bmap_test(v))) {
			free_non_seg(p);
			return;
		}
		if (__atomic_load_n(&seg->owner_heap, __ATOMIC_ACQUIRE) == (uintptr_t)h)
			__atomic_store_n(&h->fast_seg, seg_base, __ATOMIC_RELAXED);
		else
			is_local = 0;
	}

	size_t slice_idx = (v & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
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
		xfree_publish_slot(page, p, w, bit);
		check_heap_pending_trim(h);
		return;
	}

	int bin = page->bin;
	if (MI_LIKELY(bin < MI_MAG_BINS && __atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) == 0)) {
		uint32_t top = h->mag_hdr[bin].top;
		uint32_t cap = h->mag_hdr[bin].cap;
		if (MI_LIKELY(top < cap)) {
			store_slot_tag_ordered(p, tag);
			check_no_concurrent_xfree(page, w, bit);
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
	size_t slice_idx = (v & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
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
	if (MI_UNLIKELY(__atomic_load_n(mi_slot_tag_cptr((const void *)v), __ATOMIC_ACQUIRE) == mi_free_tag(v, __minano_secret)))
		a_crash();
	if (seg_out)
		*seg_out = seg;
	return page;
}

size_t malloc_usable_size(void *p)
{
	if (!p) return 0;
	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & 15UL) != 0))
		a_crash();

	if (MI_LIKELY(mi_seg_bmap_test(v)))
		return __atomic_load_n(&validate_seg_live_page(v, 0)->stride, __ATOMIC_RELAXED);

	if ((v & 4095UL) != 0 || !__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		a_crash();
	huge_lock();
	mi_huge_t *node = find_huge_locked(v);
	if (!node) {
		huge_unlock();
		a_crash();
	}
	size_t sz = node->map_size;
	huge_unlock();
	return sz;
}

static __attribute__((__noinline__)) void *realloc_move_seg(void *p, size_t n, size_t old_cap)
{
	void *np = __libc_malloc_impl(n);
	if (!np) return 0;
	size_t copy = n < old_cap ? n : old_cap;
	if (copy) memcpy(np, p, copy);
	__libc_free(p);
	return np;
}

static __attribute__((__noinline__)) void *realloc_large_span(mi_segment_t *seg, mi_page_t *page, void *p, size_t n, size_t old_cap)
{
	size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
	if (n <= MI_MAX_BIN_OBJ_SIZE || n > MI_MAX_SPAN_OBJ_SIZE ||
	    (mthresh > 0 && mthresh < MI_MAX_SPAN_OBJ_SIZE && n >= mthresh) ||
	    __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0)
		return realloc_move_seg(p, n, old_cap);

	unsigned old_k = __atomic_load_n(&page->slice_cnt, __ATOMIC_RELAXED);
	unsigned new_k = (unsigned)((n + MI_SLICE_SIZE - 1UL) >> MI_SLICE_SHIFT);
	if (new_k == old_k)
		return p;

	mi_heap_t *h = mi_tls_heap();
	if (h && __atomic_load_n(&page->owner_heap, __ATOMIC_ACQUIRE) == (uintptr_t)h) {
		unsigned s = (unsigned)(page - seg->pages);
		if (new_k < old_k) {
			LOCK(h->slice_lock);
			unsigned diff = old_k - new_k;
			uint32_t rel_mask = mi_slice_range_mask(s + new_k, diff);
			for (unsigned j = new_k; j < old_k; j++)
				__atomic_store_n(&seg->pages[s + j].lead_offset, 0, __ATOMIC_RELAXED);
			size_t new_bytes = (size_t)new_k << MI_SLICE_SHIFT;
			__atomic_store_n(&page->slice_cnt, (uint8_t)new_k, __ATOMIC_RELAXED);
			__atomic_store_n(&page->stride, new_bytes, __ATOMIC_RELAXED);
			__atomic_store_n(&page->data_len, new_bytes, __ATOMIC_RELAXED);
			page->bump_cur = page->data_start + new_bytes;
			page->bump_end = page->data_start + new_bytes;
			__atomic_signal_fence(__ATOMIC_RELEASE);
			seg->dirty_slices |= rel_mask;
			seg->free_slices |= rel_mask;
			seg->used_slices -= diff;
			heap_avail_sync_locked(h, seg);
			UNLOCK(h->slice_lock);
			return p;
		}
		if (s + new_k <= MI_SLICES_PER_SEG) {
			unsigned extra = new_k - old_k;
			uint32_t need_mask = mi_slice_range_mask(s + old_k, extra);
			LOCK(h->slice_lock);
			if ((seg->free_slices & need_mask) != need_mask &&
			    __atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0)
				drain_heap_xfree_spans_locked(h);
			if ((seg->free_slices & need_mask) == need_mask) {
				seg->dirty_slices |= need_mask;
				seg->used_slices += extra;
				seg->free_slices &= ~need_mask;
				heap_avail_sync_locked(h, seg);
				for (unsigned j = old_k; j < new_k; j++)
					__atomic_store_n(&seg->pages[s + j].lead_offset, (uint8_t)j, __ATOMIC_RELAXED);
				size_t new_bytes = (size_t)new_k << MI_SLICE_SHIFT;
				__atomic_store_n(&page->slice_cnt, (uint8_t)new_k, __ATOMIC_RELAXED);
				__atomic_store_n(&page->stride, new_bytes, __ATOMIC_RELAXED);
				__atomic_store_n(&page->data_len, new_bytes, __ATOMIC_RELAXED);
				page->bump_cur = page->data_start + new_bytes;
				page->bump_end = page->data_start + new_bytes;
				UNLOCK(h->slice_lock);
				return p;
			}
			UNLOCK(h->slice_lock);
		}
	}
	return realloc_move_seg(p, n, old_cap);
}

static __attribute__((__noinline__)) void *realloc_huge_slow(void *p, size_t n)
{
	uintptr_t v = (uintptr_t)p;
	if ((v & 4095UL) != 0 || !__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		a_crash();

	huge_lock();
	mi_huge_t *node = find_huge_locked(v);
	if (!node) {
		huge_unlock();
		a_crash();
	}
	size_t old_cap = node->map_size;
	size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
	int stay_huge = (n > MI_MAX_SPAN_OBJ_SIZE ||
	                 (mthresh > 0 && mthresh < MI_MAX_SPAN_OBJ_SIZE && n >= mthresh));

	if (stay_huge) {
		size_t new_map = ((n ? n : 1) + 4095UL) & ~4095UL;
		if (new_map == old_cap) {
			node->user_size = n;
			huge_unlock();
			return p;
		}
		uintptr_t old_base = node->map_base;
		size_t b_old = huge_hash(old_base);
		if (node->prev) node->prev->next = node->next;
		else g_huge_buckets[b_old] = node->next;
		if (node->next) node->next->prev = node->prev;
		huge_unlock();

		void *moved = __mremap((void *)old_base, old_cap, new_map, MREMAP_MAYMOVE);
		if (moved != MAP_FAILED) {
			huge_lock();
			node->user_ptr = (uintptr_t)moved;
			node->user_size = n;
			node->map_base = (uintptr_t)moved;
			node->map_size = new_map;
			node->cookie = (uintptr_t)moved ^ __minano_secret;
			insert_huge_locked(node);
			__minano_huge_cur_bytes = __minano_huge_cur_bytes >= old_cap
				? __minano_huge_cur_bytes - old_cap + new_map : new_map;
			if (__minano_huge_cur_bytes > __minano_huge_max_bytes)
				__minano_huge_max_bytes = __minano_huge_cur_bytes;
			huge_unlock();
			return moved;
		}

		huge_lock();
		insert_huge_locked(node);
	}
	huge_unlock();

	return realloc_move_seg(p, n, old_cap);
}

void *__libc_realloc(void *p, size_t n)
{
	if (!p) return __libc_malloc_impl(n);
	if (MI_UNLIKELY(n >= SIZE_MAX / 2 - 4096)) {
		errno = ENOMEM;
		return 0;
	}

	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & 15UL) != 0))
		a_crash();

	if (MI_LIKELY(mi_seg_bmap_test(v))) {
		mi_segment_t *seg;
		mi_page_t *page = validate_seg_live_page(v, &seg);
		size_t old_cap = __atomic_load_n(&page->stride, __ATOMIC_RELAXED);
		if (MI_UNLIKELY(page->bin == MI_BIN_LARGE_SPAN))
			return realloc_large_span(seg, page, p, n, old_cap);
		if (n <= old_cap && (old_cap <= 64UL || n >= (old_cap >> 1)) &&
		    __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) == 0)
			return p;
		return realloc_move_seg(p, n, old_cap);
	}

	return realloc_huge_slow(p, n);
}

static void *aligned_alloc_internal(size_t align, size_t len, int check_replaced)
{
	if (MI_UNLIKELY(align == 0 || (align & (align - 1UL)) != 0)) {
		errno = EINVAL;
		return 0;
	}
	if (MI_UNLIKELY(len > SIZE_MAX - align || len >= SIZE_MAX / 2 - 4096)) {
		errno = ENOMEM;
		return 0;
	}
	if (MI_UNLIKELY(check_replaced && __malloc_replaced && !__aligned_alloc_replaced)) {
		errno = ENOMEM;
		return 0;
	}

	if (align <= MI_ALIGN_UNIT)
		return __libc_malloc_impl(len);

	if (align <= MI_SLICE_SIZE && len <= MI_MAX_SPAN_OBJ_SIZE) {
		size_t req = len > align ? len : align;
		size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
		if (mthresh == 0 || req < mthresh) {
			if (req <= MI_MAX_BIN_OBJ_SIZE) {
				int bin = mi_size_to_bin(req);
				while (bin < MI_BIN_COUNT && (__minano_bin_strides[bin] & (align - 1UL)) != 0)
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
			return alloc_large_span(mi_tls_heap(), req, 0);
		}
	}

	return alloc_huge(len, align, 0);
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

int __malloc_allzerop(void *p)
{
	if (!p || __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED))
		return 0;
	uintptr_t v = (uintptr_t)p;
	if ((v & 4095UL) != 0 || !__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		return 0;
	if (mi_seg_bmap_test(v))
		return 0;
	huge_lock();
	int is_huge = (find_huge_locked(v) != 0);
	huge_unlock();
	return is_huge;
}

void __malloc_donate(char *start, char *end)
{
	(void)start;
	(void)end;
}

hidden void __malloc_thread_cleanup(void)
{
	struct pthread *self = __pthread_self();
	if (!self) return;
	mi_heap_t *h = (mi_heap_t *)self->malloc_tls;
	if (!h) return;

	for (int b = 0; b < MI_MAG_BINS; b++) {
		if (h->mag_hdr[b].top)
			flush_mag_entries(h, b, 0);
	}

	self->malloc_tls = 0;
	__atomic_store_n(&h->fast_seg, UINTPTR_MAX, __ATOMIC_RELEASE);

	heaps_lock();
	LOCK(h->slice_lock);
	for (mi_segment_t *sseg = h->seg_head; sseg; sseg = sseg->next) {
		heap_unmark_warm_seg_locked(sseg);
		for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
			if (sseg->free_slices & (1U << s)) {
				s++;
				continue;
			}
			mi_page_t *p = &sseg->pages[s];
			unsigned k = p->slice_cnt ? p->slice_cnt : 1;
			p->prev = p->next = 0;
			p->in_bin = 0;
			__atomic_store_n(&p->owner_heap, MI_OWNER_ABANDONED, __ATOMIC_SEQ_CST);
			if (page_drain_and_can_release(p)) {
				segment_release_page_slices(sseg, p);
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

	seg_lock();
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
			seg->next = __minano_abandoned_segs;
			if (__minano_abandoned_segs)
				__minano_abandoned_segs->prev = seg;
			__minano_abandoned_segs = seg;
		}
		seg = next_seg;
	}

	if (h->prev_heap) h->prev_heap->next_heap = h->next_heap;
	else g_active_heaps = h->next_heap;
	if (h->next_heap) h->next_heap->prev_heap = h->prev_heap;
	h->prev_heap = 0;
	if (h == g_main_heap_ptr)
		g_main_heap_active = 0;
	h->next_heap = g_free_heaps;
	g_free_heaps = h;
	seg_unlock();
	UNLOCK(h->slice_lock);
	heaps_unlock();

	while (empty_segs) {
		mi_segment_t *nxt = empty_segs->next;
		empty_segs->next = 0;
		release_empty_segment(empty_segs, 0);
		empty_segs = nxt;
	}
}

hidden void __minano_trim_heap_pages(mi_heap_t *h, size_t *trimmed_bytes)
{
	if (!h) return;
	__atomic_store_n(&h->need_trim, 0, __ATOMIC_RELAXED);
	for (int b = 0; b < MI_MAG_BINS; b++) {
		if (h->mag_hdr[b].top)
			flush_mag_entries(h, b, 0);
	}
	if (__atomic_load_n(&h->delayed_xfree, __ATOMIC_ACQUIRE) != 0)
		drain_delayed_xfree(h);

	size_t halloc_sz = (sizeof(mi_heap_t) + 4095UL) & ~4095UL;
	uintptr_t ms0 = ((uintptr_t)h->mag_slots + 4095UL) & ~4095UL;
	uintptr_t ms1 = (uintptr_t)h + halloc_sz;
	if (ms1 > ms0 && __madvise((void *)ms0, ms1 - ms0, MADV_DONTNEED) == 0 && trimmed_bytes)
		*trimmed_bytes += (ms1 - ms0);

	mi_segment_t *unmap_list = 0;
	LOCK(h->slice_lock);
	if (__atomic_load_n(&h->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0)
		drain_heap_xfree_spans_locked(h);
	mi_segment_t *seg = h->seg_head;
	while (seg) {
		mi_segment_t *next_seg = seg->next;
		for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
			if (seg->free_slices & (1U << s)) {
				s++;
				continue;
			}
			mi_page_t *p = &seg->pages[s];
			unsigned k = p->slice_cnt ? p->slice_cnt : 1;
			if (page_drain_and_can_release(p)) {
				if (p->bin < MI_BIN_COUNT) {
					detach_queued_bin_page(h, p);
					heap_unlink_page(h, p->bin, p);
				} else {
					detach_queued_span_locked(h, p);
				}
				segment_release_page_slices(seg, p);
			}
			s += k;
		}

		if (seg->used_slices == 0) {
			heap_unmark_warm_seg_locked(seg);
			seg_lock();
			__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
			heap_remove_segment_locked(h, seg);
			mi_seg_bmap_clear((uintptr_t)seg);
			seg_all_remove(seg);
			seg_unlock();
			seg->next = unmap_list;
			unmap_list = seg;
		} else {
			uint32_t purge_mask = seg->free_slices & seg->dirty_slices;
			if (purge_mask) {
				purge_seg_slices(seg, purge_mask, trimmed_bytes);
				seg->dirty_slices &= ~purge_mask;
			}
		}
		seg = next_seg;
	}
	UNLOCK(h->slice_lock);

	while (unmap_list) {
		mi_segment_t *nxt = unmap_list->next;
		if (__munmap(unmap_list, MI_SEG_SIZE) == 0 && trimmed_bytes)
			*trimmed_bytes += MI_SEG_SIZE;
		unmap_list = nxt;
	}
}

hidden void __minano_trim_other_heaps(mi_heap_t *caller, size_t *trimmed_bytes)
{
	mi_segment_t *unmap_list = 0;
	heaps_lock();
	for (mi_heap_t *cur = g_active_heaps; cur; cur = cur->next_heap) {
		if (cur == caller)
			continue;
		__atomic_store_n(&cur->need_trim, 1, __ATOMIC_RELEASE);
		LOCK(cur->slice_lock);
		if (__atomic_load_n(&cur->delayed_xfree_spans, __ATOMIC_ACQUIRE) != 0)
			drain_heap_xfree_spans_locked(cur);
		mi_segment_t *seg = cur->seg_head;
		while (seg) {
			mi_segment_t *next_seg = seg->next;
			for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
				if (seg->free_slices & (1U << s)) {
					s++;
					continue;
				}
				mi_page_t *p = &seg->pages[s];
				unsigned k = p->slice_cnt ? p->slice_cnt : 1;
				if (p->bin == MI_BIN_LARGE_SPAN &&
				    __atomic_load_n(&p->xfree_summary, __ATOMIC_RELAXED) != 0 &&
				    page_drain_and_can_release(p)) {
					detach_queued_span_locked(cur, p);
					segment_release_page_slices(seg, p);
				}
				s += k;
			}
			if (seg->used_slices == 0) {
				heap_unmark_warm_seg_locked(seg);
				seg_lock();
				__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
				heap_remove_segment_locked(cur, seg);
				mi_seg_bmap_clear((uintptr_t)seg);
				seg_all_remove(seg);
				seg_unlock();
				seg->next = unmap_list;
				unmap_list = seg;
			} else {
				uint32_t pmask = seg->free_slices & seg->dirty_slices;
				if (pmask) {
					purge_seg_slices(seg, pmask, trimmed_bytes);
					seg->dirty_slices &= ~pmask;
				}
			}
			seg = next_seg;
		}
		UNLOCK(cur->slice_lock);
	}
	heaps_unlock();

	while (unmap_list) {
		mi_segment_t *nxt = unmap_list->next;
		if (__munmap(unmap_list, MI_SEG_SIZE) == 0 && trimmed_bytes)
			*trimmed_bytes += MI_SEG_SIZE;
		unmap_list = nxt;
	}
}

hidden void __minano_trim_free_heaps(size_t *trimmed_bytes)
{
	size_t alloc_sz = (sizeof(mi_heap_t) + 4095UL) & ~4095UL;
	for (;;) {
		mi_heap_t *batch[16];
		size_t n = 0;
		heaps_lock();
		mi_heap_t *keep = 0;
		while (g_free_heaps && n < 16) {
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
		heaps_unlock();
		if (!n) break;
		for (size_t i = 0; i < n; i++) {
			if (__munmap(batch[i], alloc_sz) == 0 && trimmed_bytes)
				*trimmed_bytes += alloc_sz;
		}
	}
}

static void fork_salvage_vanished_heap(mi_heap_t *cur)
{
	if (!__minano_seg_bmap)
		return;
	uintptr_t mkey = cur->mag_key;
	uint64_t secret = __minano_secret;
	for (int b = 0; b < MI_MAG_BINS; b++) {
		uint32_t top = cur->mag_hdr[b].top;
		if (top > MI_MAG_SLOTS) top = MI_MAG_SLOTS;
		for (uint32_t ti = 0; ti < top; ti++) {
			uintptr_t pa = cur->mag_slots[b][ti] ^ mkey;
			if ((pa & 15UL) != 0 || !mi_seg_bmap_test(pa)) continue;
			mi_segment_t *seg = (mi_segment_t *)(pa & MI_SEG_MASK);
			size_t slice_idx = (pa & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
			if (slice_idx == 0 || (seg->free_slices & (1U << slice_idx))) continue;
			mi_page_t *page = &seg->pages[slice_idx];
			if (page->lead_offset >= slice_idx) continue;
			page -= page->lead_offset;
			if (!page->capacity || (pa - page->data_start) >= page->data_len) continue;
			uint64_t idx = mi_rotr64(pa - page->data_start, page->shift) * page->inv64_odd;
			if (idx >= page->capacity) continue;
			if (*mi_slot_tag_cptr((const void *)pa) != mi_free_tag(pa, secret)) continue;
			uint32_t w = (uint32_t)(idx >> MI_BMAP_SHIFT);
			mi_bmap_t bit = MI_BMAP_ONE << (idx & MI_BMAP_MASK);
			if ((page->owner_bmap[w] & bit) && !(page->xfree_bmap[w] & bit)) {
				page->xfree_bmap[w] |= bit;
				page->xfree_summary |= (MI_BMAP_ONE << (w >> MI_SUM_GROUP_SHIFT));
			}
		}
	}
}

void __malloc_atfork(int who)
{
	if (who < 0) {
		heaps_lock();
		for (mi_heap_t *h = g_active_heaps; h; h = h->next_heap)
			LOCK(h->slice_lock);
		seg_lock();
		huge_lock();
	} else if (who == 0) {
		huge_unlock();
		seg_unlock();
		for (mi_heap_t *h = g_active_heaps; h; h = h->next_heap)
			UNLOCK(h->slice_lock);
		heaps_unlock();
	} else {
		/* Child after fork (single-threaded): reset locks, clear any vanished
		 * inflight counters, and transition vanished heaps' segments/pages */
		__minano_huge_lock[0] = 0;
		__minano_seg_lock[0] = 0;
		__minano_heaps_lock[0] = 0;
		for (mi_heap_t *h = g_active_heaps; h; h = h->next_heap)
			h->slice_lock[0] = 0;

		for (mi_segment_t *aseg = __minano_all_segs; aseg; aseg = aseg->all_next) {
			for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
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

		struct pthread *self = __pthread_self();
		mi_heap_t *self_h = self ? (mi_heap_t *)self->malloc_tls : 0;

		for (mi_heap_t *h = g_active_heaps; h; h = h->next_heap) {
			if (h != self_h)
				fork_salvage_vanished_heap(h);
		}

		mi_segment_t *empty_segs = 0;
		mi_heap_t *cur = g_active_heaps;
		g_active_heaps = 0;

		size_t kept_warm = 0;
		while (cur) {
			mi_heap_t *next_h = cur->next_heap;
			__atomic_store_n(&cur->delayed_xfree, 0, __ATOMIC_RELAXED);
			__atomic_store_n(&cur->delayed_xfree_spans, 0, __ATOMIC_RELAXED);
			cur->cur_seg = (cur == self_h) ? cur->seg_head : 0;
			cur->avail_mask = 0;
			memset(cur->avail_bins, 0, sizeof(cur->avail_bins));
			if (cur == self_h) {
				cur->prev_heap = 0;
				cur->next_heap = 0;
				g_active_heaps = cur;
				for (mi_segment_t *s = cur->seg_head; s; s = s->next) {
					s->avail_prev = s->avail_next = 0;
					s->avail_bin = 0;
					for (size_t sl = 1; sl < MI_SLICES_PER_SEG; ) {
						if (s->free_slices & (1U << sl)) {
							sl++;
							continue;
						}
						mi_page_t *p = &s->pages[sl];
						unsigned k = p->slice_cnt ? p->slice_cnt : 1;
						p->xfree_next = 0;
						page_collect_xthread(p);
						if (p->bin == MI_BIN_LARGE_SPAN) {
							if (__atomic_load_n(&p->used, __ATOMIC_RELAXED) == 0) {
								__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
								segment_release_page_slices(s, p);
							} else {
								__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_RELAXED);
							}
						} else if (p->in_bin) {
							__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
						} else if (__atomic_load_n(&p->used, __ATOMIC_RELAXED) == 0) {
							__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
							segment_release_page_slices(s, p);
						} else if (p->free || p->bump_cur < p->bump_end) {
							__atomic_store_n(&p->xfree_state, MI_XFREE_NORMAL, __ATOMIC_RELAXED);
							heap_link_page_front(cur, p->bin, p);
						} else {
							__atomic_store_n(&p->xfree_state, MI_XFREE_FULL, __ATOMIC_RELAXED);
						}
						sl += k;
					}
					heap_avail_sync_locked(cur, s);
					if (s->is_warm_empty)
						kept_warm++;
				}
			} else {
				mi_segment_t *seg = cur->seg_head;
				cur->seg_head = 0;
				cur->seg_count = 0;
				while (seg) {
					mi_segment_t *next_seg = seg->next;
					seg->is_warm_empty = 0;
					seg->avail_prev = seg->avail_next = 0;
					seg->avail_bin = 0;
					__atomic_store_n(&seg->owner_heap, MI_OWNER_ABANDONED, __ATOMIC_RELAXED);
					for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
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
						page_collect_xthread(p);
						if (__atomic_load_n(&p->used, __ATOMIC_RELAXED) == 0)
							segment_release_page_slices(seg, p);
						s += k;
					}
					if (seg->used_slices == 0) {
						__atomic_store_n(&seg->owner_heap, MI_OWNER_FREE, __ATOMIC_RELAXED);
						seg->prev = 0;
						seg->next = empty_segs;
						empty_segs = seg;
					} else {
						seg->prev = 0;
						seg->next = __minano_abandoned_segs;
						if (__minano_abandoned_segs)
							__minano_abandoned_segs->prev = seg;
						__minano_abandoned_segs = seg;
					}
					seg = next_seg;
				}
				if (cur == g_main_heap_ptr)
					g_main_heap_active = 0;
				cur->prev_heap = 0;
				cur->next_heap = g_free_heaps;
				g_free_heaps = cur;
			}
			cur = next_h;
		}
		__atomic_store_n(&__minano_heap_warm_segs, kept_warm, __ATOMIC_RELAXED);

		while (empty_segs) {
			mi_segment_t *nxt = empty_segs->next;
			empty_segs->next = 0;
			release_empty_segment(empty_segs, 0);
			empty_segs = nxt;
		}
	}
}

static void stats_accum_seg(const mi_segment_t *seg, struct mallinfo2 *mi,
                            size_t *bin_cnt, size_t *bin_bytes)
{
	size_t used_sl = seg->used_slices;
	size_t dirty_free_sl = (size_t)__builtin_popcount(seg->free_slices & seg->dirty_slices);
	mi->arena += (used_sl + dirty_free_sl) * MI_SLICE_SIZE;

	uint32_t fmask = seg->free_slices;
	for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
		if (fmask & (1U << s)) {
			s++;
			continue;
		}
		const mi_page_t *p = &seg->pages[s];
		unsigned k = __atomic_load_n(&p->slice_cnt, __ATOMIC_RELAXED);
		if (!k) k = 1;
		uint32_t cap = __atomic_load_n(&p->capacity, __ATOMIC_RELAXED);
		uint32_t u = __atomic_load_n(&p->used, __ATOMIC_RELAXED);
		if (u > cap) u = cap;
		size_t st = __atomic_load_n(&p->stride, __ATOMIC_RELAXED);
		mi->uordblks += (size_t)u * st;
		size_t nfree = cap - u;
		mi->ordblks += nfree;
		if (bin_cnt && nfree > 0 && p->bin < MI_BIN_COUNT) {
			bin_cnt[p->bin] += nfree;
			bin_bytes[p->bin] += nfree * st;
		}
		s += k;
	}
}

hidden void __minano_collect_stats(struct mallinfo2 *mi_out, size_t *bin_cnt,
                                   size_t *bin_bytes, size_t *sys_max_out)
{
	struct mallinfo2 mi = { 0 };
	size_t mag_bytes = 0;
	size_t mag_blocks = 0;

	heaps_lock();
	for (mi_heap_t *h = g_active_heaps; h; h = h->next_heap)
		LOCK(h->slice_lock);
	seg_lock();
	huge_lock();

	for (mi_heap_t *h = g_active_heaps; h; h = h->next_heap) {
		for (int b = 0; b < MI_MAG_BINS; b++) {
			uint16_t top = __atomic_load_n(&h->mag_hdr[b].top, __ATOMIC_RELAXED);
			if (top > MI_MAG_SLOTS) top = MI_MAG_SLOTS;
			if (top) {
				size_t bytes = (size_t)top * __minano_bin_strides[b];
				mag_blocks += top;
				mag_bytes += bytes;
				if (bin_cnt) {
					bin_cnt[b] += top;
					bin_bytes[b] += bytes;
				}
			}
		}
		for (const mi_segment_t *seg = h->seg_head; seg; seg = seg->next)
			stats_accum_seg(seg, &mi, bin_cnt, bin_bytes);
	}

	for (const mi_segment_t *seg = __minano_abandoned_segs; seg; seg = seg->next)
		stats_accum_seg(seg, &mi, bin_cnt, bin_bytes);

	for (const mi_segment_t *seg = __minano_free_segs; seg; seg = seg->next) {
		size_t dirty_free_sl = (size_t)__builtin_popcount(seg->free_slices & seg->dirty_slices);
		if (dirty_free_sl) {
			mi.arena += dirty_free_sl * MI_SLICE_SIZE;
			mi.ordblks += 1;
		}
	}

	if (mi.uordblks >= mag_bytes)
		mi.uordblks -= mag_bytes;
	else
		mi.uordblks = 0;
	if (mi.uordblks > mi.arena)
		mi.uordblks = mi.arena;
	mi.ordblks += mag_blocks;
	mi.fordblks = mi.arena - mi.uordblks;

	mi.hblks = __minano_huge_cur_cnt;
	mi.hblkhd = __minano_huge_cur_bytes;

	size_t cur_sys = mi.arena + mi.hblkhd;
	if (cur_sys > __minano_sys_max_bytes)
		__minano_sys_max_bytes = cur_sys;
	if (sys_max_out)
		*sys_max_out = __minano_sys_max_bytes;

	huge_unlock();
	seg_unlock();
	for (mi_heap_t *h = g_active_heaps; h; h = h->next_heap)
		UNLOCK(h->slice_lock);
	heaps_unlock();

	if (mi_out)
		*mi_out = mi;
}
