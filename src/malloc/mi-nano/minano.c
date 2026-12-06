#define _BSD_SOURCE
#include <stdlib.h>
#include <malloc.h>
#include "minano.h"

#define seg_lock    mi_seg_lock
#define seg_unlock  mi_seg_unlock
#define huge_lock   mi_huge_lock
#define huge_unlock mi_huge_unlock

hidden const uint32_t __minano_bin_strides[MI_BIN_COUNT] = {
	16,     32,     48,     64,
	80,     96,     112,    128,
	160,    192,    224,    256,
	320,    384,    448,    512,
	640,    768,    896,    1024,
	1280,   1536,   1792,   2048,
	2560,   3072,   3584,   4096,
	5120,   6144,   7168,   8192,
	10240,  12288,  14336,  16384,
	20480,  24576,  28672,  32768,
	40960,  49152,  57344,  65536,
	81920,  98304,  114688, 131072
};

static const uint8_t small_w2bin[MI_SMALL_DIRECT_LEN] = {
	0,  0,  1,  2,  3,  4,  5,  6,  7,
	8,  8,  9,  9,  10, 10, 11, 11,
	12, 12, 12, 12, 13, 13, 13, 13, 14, 14, 14, 14, 15, 15, 15, 15,
	16, 16, 16, 16, 16, 16, 16, 16,
	17, 17, 17, 17, 17, 17, 17, 17,
	18, 18, 18, 18, 18, 18, 18, 18,
	19, 19, 19, 19, 19, 19, 19, 19
};

static const uint8_t bin_shifts[MI_BIN_COUNT] = {
	4,  5,  4,  6,
	4,  5,  4,  7,
	5,  6,  5,  8,
	6,  7,  6,  9,
	7,  8,  7,  10,
	8,  9,  8,  11,
	9,  10, 9,  12,
	10, 11, 10, 13,
	11, 12, 11, 14,
	12, 13, 12, 15,
	13, 14, 13, 16,
	14, 15, 14, 17
};

static const uint8_t bin_slice_cnt[MI_BIN_COUNT] = {
	1, 1, 1, 1,  1, 1, 1, 1,  1, 1, 1, 1,  1, 1, 1, 1,
	1, 1, 1, 1,  1, 1, 1, 1,  1, 1, 1, 1,  1, 1, 1, 1,
	2, 2, 2, 2,  4, 4, 4, 4,  4, 4, 4, 4,  8, 8, 8, 8
};

static const uint64_t odd_inv_tab[8] = {
	0, MI_INV64_1, 0, MI_INV64_3, 0, MI_INV64_5, 0, MI_INV64_7
};

hidden uint64_t *__minano_seg_bmap;
hidden volatile int __minano_seg_lock[1];
hidden volatile int __minano_huge_lock[1];
hidden uint64_t __minano_secret;
hidden int __minano_init_done;
hidden int __minano_perturb;
hidden uint8_t __minano_slow_flags;

hidden mi_segment_t *__minano_all_segs;
hidden mi_segment_t *__minano_free_segs;
hidden size_t __minano_free_seg_cnt;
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
	size_t bmap_bytes = 8UL * 1024UL * 1024UL;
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
	__minano_ensure_tune();
	__atomic_store_n(&__minano_seg_bmap, (uint64_t *)bm, __ATOMIC_RELEASE);
	__atomic_store_n(&__minano_init_done, 1, __ATOMIC_RELEASE);
}

static void heap_init_struct(mi_heap_t *h, uintptr_t salt)
{
	memset(h, 0, sizeof(*h));
	uint64_t seed = __minano_secret ^ (uintptr_t)h ^ (salt * UINT64_C(0x9e3779b97f4a7c15));
	h->rng_state = mi_splitmix64(&seed) | UINT64_C(1);
	h->mag_key = mi_splitmix64(&h->rng_state);
	h->secret_copy = __minano_secret;
	h->fast_seg = UINTPTR_MAX;
}

static inline uint16_t default_mag_cap(int bin)
{
	return (bin < 20) ? 64u : ((bin < 28) ? 24u : 12u);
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

static void heap_move_page_back(mi_heap_t *h, int bin, mi_page_t *page)
{
	if (!page->in_bin || !page->next) return;
	if (page->prev) page->prev->next = page->next;
	else h->pages[bin] = page->next;
	page->next->prev = page->prev;

	mi_page_t *tail = h->pages_tail[bin];
	tail->next = page;
	page->prev = tail;
	page->next = 0;
	h->pages_tail[bin] = page;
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

static inline void seg_bmap_set(uintptr_t seg_addr)
{
	size_t idx = seg_addr >> MI_SEG_SHIFT;
	__atomic_fetch_or(&__minano_seg_bmap[idx >> 6], UINT64_C(1) << (idx & 63), __ATOMIC_RELEASE);
}

static inline void seg_bmap_clear(uintptr_t seg_addr)
{
	size_t idx = seg_addr >> MI_SEG_SHIFT;
	__atomic_fetch_and(&__minano_seg_bmap[idx >> 6], ~(UINT64_C(1) << (idx & 63)), __ATOMIC_RELEASE);
}

static int init_fresh_segment(mi_segment_t *seg, uintptr_t owner)
{
	if (((uintptr_t)seg >> 47) != 0)
		return -1;
	if (__mprotect((unsigned char *)seg + MI_SEG_GUARD_OFF, MI_SEG_GUARD_LEN, PROT_NONE) != 0 && errno != ENOSYS)
		return -1;
	seg->cookie = (uintptr_t)seg ^ __minano_secret;
	seg->owner_heap = owner;
	seg->free_slices = 0xFFFFFFFEU;
	seg->dirty_slices = 0;
	seg->used_slices = 0;
	seg->abandoned_ops = 0;
	seg_all_add(seg);
	seg_bmap_set((uintptr_t)seg);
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
		seg->next = seg->prev = 0;
		seg->owner_heap = (uintptr_t)h;
		seg->free_slices = 0xFFFFFFFEU;
		seg->used_slices = 0;
		seg->abandoned_ops = 0;
		return seg;
	}

	size_t count = libc.threaded ? 4 : 1;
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
	h->seg_count++;
	h->fast_seg = (uintptr_t)seg;
}

static void heap_remove_segment_locked(mi_heap_t *h, mi_segment_t *seg)
{
	if (seg->prev) seg->prev->next = seg->next;
	else h->seg_head = seg->next;
	if (seg->next) seg->next->prev = seg->prev;
	seg->prev = seg->next = 0;
	h->seg_count--;
	if (h->fast_seg == (uintptr_t)seg)
		h->fast_seg = h->seg_head ? (uintptr_t)h->seg_head : UINTPTR_MAX;
}

static void release_empty_segment(mi_segment_t *seg)
{
	if (seg->dirty_slices) {
		uint32_t d = seg->dirty_slices;
		while (d) {
			unsigned s = (unsigned)__builtin_ctz(d);
			__madvise((unsigned char *)seg + ((size_t)s << MI_SLICE_SHIFT), MI_SLICE_SIZE, MADV_DONTNEED);
			d &= d - 1u;
		}
		seg->dirty_slices = 0;
	}

	int do_unmap = 0;
	seg_lock();
	size_t max_cached = libc.threaded ? 8 : 2;
	if (__minano_free_seg_cnt < max_cached) {
		seg->owner_heap = MI_OWNER_FREE;
		seg->free_slices = 0xFFFFFFFEU;
		seg->used_slices = 0;
		seg->next = __minano_free_segs;
		seg->prev = 0;
		__minano_free_segs = seg;
		__minano_free_seg_cnt++;
	} else {
		seg_bmap_clear((uintptr_t)seg);
		seg_all_remove(seg);
		do_unmap = 1;
	}
	seg_unlock();

	if (do_unmap)
		__munmap(seg, MI_SEG_SIZE);
}

static int find_contiguous_slices(uint32_t free_mask, unsigned k)
{
	uint32_t m = free_mask;
	if (k >= 2) m &= (m >> 1);
	if (k >= 4) m &= (m >> 2);
	if (k >= 8) m &= (m >> 4);
	return m ? __builtin_ctz(m) : -1;
}

static void segment_release_page_slices(mi_segment_t *seg, mi_page_t *page)
{
	size_t s = (size_t)(page - seg->pages);
	unsigned k = page->slice_cnt;
	uint32_t mask = ((1U << k) - 1U) << s;

	seg->free_slices |= mask;
	seg->used_slices -= k;
	__atomic_signal_fence(__ATOMIC_RELEASE);

	__atomic_store_n(&page->capacity, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&page->owner_heap, MI_OWNER_FREE, __ATOMIC_RELEASE);
	for (unsigned j = 1; j < k; j++)
		seg->pages[s + j].lead_offset = 0;
	page->free = 0;
	page->bump_cur = page->bump_end = 0;
	page->slice_cnt = 0;
}

/* Drain out-of-band wait-free xfree_bmap into page->free without remote payload chasing */
static __attribute__((__noinline__)) uint32_t page_collect_xthread(mi_page_t *page)
{
	uint64_t sum = __atomic_exchange_n(&page->xfree_summary, 0, __ATOMIC_ACQUIRE);
	if (!sum) return 0;

	uint32_t cnt = 0;
	uintptr_t dstart = page->data_start;
	size_t stride = page->stride;
	uint64_t lkey = page->xor_key;
	uint64_t secret = __minano_secret;
	uint64_t *obmap = page->owner_bmap;
	uint64_t *xbmap = page->xfree_bmap;
	void *new_head = page->free;

	while (sum) {
		unsigned w = (unsigned)__builtin_ctzll(sum);
		sum &= sum - 1ULL;
		uint64_t m = __atomic_exchange_n(&xbmap[w], 0, __ATOMIC_ACQUIRE);
		if (!m) continue;
		if (MI_UNLIKELY((obmap[w] & m) != m))
			a_crash();
		obmap[w] &= ~m;
		uint32_t base_idx = w << 6;
		while (m) {
			unsigned bit_i = (unsigned)__builtin_ctzll(m);
			m &= m - 1ULL;
			uint32_t idx = base_idx + bit_i;
			uintptr_t cur = dstart + (size_t)idx * stride;
			*(uint64_t *)cur = mi_enc_slot((uintptr_t)new_head, idx, (const void *)cur, lkey);
			((uint64_t *)cur)[1] = mi_free_tag(cur, secret);
			new_head = (void *)cur;
			cnt++;
		}
	}

	page->free = new_head;
	if (MI_UNLIKELY(cnt > page->used))
		a_crash();
	page->used -= cnt;
	return cnt;
}

static int page_drain_and_can_release(mi_page_t *page)
{
	for (;;) {
		page_collect_xthread(page);
		if (page->used != 0)
			return 0;
		if (__atomic_load_n(&page->xfree_inflight, __ATOMIC_ACQUIRE) == 0) {
			if (__atomic_load_n(&page->xfree_summary, __ATOMIC_ACQUIRE) == 0)
				return 1;
			continue;
		}
		a_spin();
	}
}

static mi_segment_t *sweep_abandoned_seg_locked(mi_segment_t *seg)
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
		return seg;
	}
	return 0;
}

hidden void __minano_reclaim_abandoned(mi_heap_t *adopt_heap)
{
	if (adopt_heap)
		__minano_flush_thread_batches(adopt_heap);
	mi_segment_t *to_free = 0;
	seg_lock();
	mi_segment_t *seg = __minano_abandoned_segs;
	while (seg) {
		mi_segment_t *next_seg = seg->next;
		mi_segment_t *empty_seg = sweep_abandoned_seg_locked(seg);
		if (empty_seg) {
			empty_seg->next = to_free;
			to_free = empty_seg;
		} else if (adopt_heap) {
			if (seg->prev) seg->prev->next = seg->next;
			else __minano_abandoned_segs = seg->next;
			if (seg->next) seg->next->prev = seg->prev;
			seg->prev = seg->next = 0;

			seg->owner_heap = (uintptr_t)adopt_heap;
			heap_add_segment_locked(adopt_heap, seg);
			for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
				if (seg->free_slices & (1U << s)) {
					s++;
					continue;
				}
				mi_page_t *p = &seg->pages[s];
				unsigned k = p->slice_cnt;
				if (page_drain_and_can_release(p)) {
					segment_release_page_slices(seg, p);
				} else {
					__atomic_store_n(&p->owner_heap, (uintptr_t)adopt_heap, __ATOMIC_RELEASE);
					heap_link_page_front(adopt_heap, p->bin, p);
				}
				s += k;
			}
			break;
		}
		seg = next_seg;
	}
	seg_unlock();

	while (to_free) {
		mi_segment_t *nxt = to_free->next;
		to_free->next = 0;
		release_empty_segment(to_free);
		to_free = nxt;
	}
}

static __attribute__((__noinline__)) mi_page_t *alloc_fresh_page(mi_heap_t *h, int bin)
{
	unsigned k = bin_slice_cnt[bin];
	mi_segment_t *seg = 0;
	int s = -1;

	for (mi_segment_t *cur = h->seg_head; cur; cur = cur->next) {
		s = find_contiguous_slices(cur->free_slices, k);
		if (s > 0) {
			seg = cur;
			break;
		}
	}

	if (!seg && __atomic_load_n(&__minano_abandoned_segs, __ATOMIC_RELAXED)) {
		__minano_reclaim_abandoned(h);
		if (h->pages[bin] && (h->pages[bin]->free || h->pages[bin]->bump_cur < h->pages[bin]->bump_end))
			return h->pages[bin];
		for (mi_segment_t *cur = h->seg_head; cur; cur = cur->next) {
			s = find_contiguous_slices(cur->free_slices, k);
			if (s > 0) {
				seg = cur;
				break;
			}
		}
	}

	if (!seg) {
		seg_lock();
		seg = alloc_segment_locked(h);
		if (seg)
			heap_add_segment_locked(h, seg);
		seg_unlock();
		if (!seg) return 0;
		s = find_contiguous_slices(seg->free_slices, k);
		if (s <= 0) return 0;
	}

	uint32_t mask = ((1U << k) - 1U) << s;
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
	size_t bmap_words = (cap + 63u) >> 6;
	memset(page->owner_bmap, 0, bmap_words * sizeof(uint64_t));
	if (!fresh_zero)
		memset(page->xfree_bmap, 0, bmap_words * sizeof(uint64_t));
	page->is_zero = (uint8_t)fresh_zero;

	page->data_start = dstart;
	page->data_len = (size_t)cap * stride;
	page->stride = stride;
	page->inv64_odd = odd_inv_tab[odd];
	page->shift = (uint8_t)shift;
	page->bin = (uint8_t)bin;
	page->slice_cnt = (uint8_t)k;
	page->lead_offset = 0;

	for (unsigned j = 1; j < k; j++)
		seg->pages[s + j].lead_offset = (uint8_t)j;
	__atomic_store_n(&page->owner_heap, (uintptr_t)h, __ATOMIC_RELEASE);
	__atomic_store_n(&page->capacity, cap, __ATOMIC_RELEASE);

	__atomic_signal_fence(__ATOMIC_RELEASE);
	seg->dirty_slices |= mask;
	seg->used_slices += k;
	seg->free_slices &= ~mask;

	heap_link_page_front(h, bin, page);
	return page;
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

	seg_lock();
	if (!__minano_init_done) {
		__minano_global_init();
		if (!__minano_init_done) {
			seg_unlock();
			return 0;
		}
	}
	if (!libc.threaded && g_main_heap_active && g_main_heap_ptr) {
		h = g_main_heap_ptr;
	} else {
		h = alloc_heap_struct_locked((uintptr_t)self);
	}
	if (h)
		self->malloc_tls = h;
	seg_unlock();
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
	if (len >= SIZE_MAX / 2 - 4096) {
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
	uintptr_t next = (uintptr_t)(raw >> 16);
	if (MI_UNLIKELY(idx >= page->capacity ||
	                (next && (((next - page->data_start) >= page->data_len) | (next & 15UL)))))
		a_crash();
	uint64_t bit = UINT64_C(1) << (idx & 63);
	if (MI_UNLIKELY(page->owner_bmap[idx >> 6] & bit))
		a_crash();
	page->owner_bmap[idx >> 6] |= bit;
	page->free = (void *)next;
	page->used++;
}

static inline void pop_one_page_free(mi_page_t *page, void *p, uint64_t secret)
{
	if (MI_UNLIKELY(((const uint64_t *)p)[1] != mi_free_tag((uintptr_t)p, secret)))
		a_crash();
	pop_one_page_free_unchecked_tag(page, p);
}

static __attribute__((__noinline__)) void *refill_mag_from_page_free(mi_heap_t *h, int bin, mi_page_t *page)
{
	uint64_t secret = h->secret_copy;
	void *first = page->free;
	pop_one_page_free(page, first, secret);
	((uint64_t *)first)[1] = 0;

	uint32_t cap = h->mag_hdr[bin].cap;
	uint32_t target = cap - (cap >> 2);
	uint32_t top = h->mag_hdr[bin].top;
	uintptr_t *slots = h->mag_slots[bin];
	uint64_t mkey = h->mag_key;
	while (top < target && page->free) {
		void *s = page->free;
		pop_one_page_free_unchecked_tag(page, s);
		slots[top++] = (uintptr_t)s ^ mkey;
	}
	h->mag_hdr[bin].top = (uint16_t)top;
	return first;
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
	if (p->free) {
		if (use_mag) {
			ret = refill_mag_from_page_free(h, bin, p);
		} else {
			ret = p->free;
			pop_one_page_free(p, ret, h->secret_copy);
			((uint64_t *)ret)[1] = 0;
		}
		if (zero_req) {
			memset(ret, 0, req_n < 16UL ? 16UL : req_n);
			return ret;
		}
		if (MI_UNLIKELY(__atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0))
			return malloc_perturb_tail(ret, req_n);
		return ret;
	}

	ret = (void *)p->bump_cur;
	uint32_t idx = p->bump_idx++;
	p->bump_cur += p->stride;
	p->used++;
	p->owner_bmap[idx >> 6] |= (UINT64_C(1) << (idx & 63));
	if (zero_req) {
		if (!p->is_zero)
			memset(ret, 0, req_n < 16UL ? 16UL : req_n);
		return ret;
	}
	if (!p->is_zero)
		((uint64_t *)ret)[1] = 0;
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

	if (MI_UNLIKELY(__atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) != 0)) {
		size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
		if (mthresh > 0 && mthresh < MI_MAX_SEG_OBJ_SIZE && req_n >= mthresh)
			return alloc_huge(req_n, MI_ALIGN_UNIT, zero_req);
	}

	int use_mag = (bin < MI_MAG_BINS);
	if (use_mag) {
		if (!h->mag_hdr[bin].cap)
			h->mag_hdr[bin].cap = default_mag_cap(bin);
		uint32_t top = h->mag_hdr[bin].top;
		if (top > 0) {
			top--;
			h->mag_hdr[bin].top = (uint16_t)top;
			uintptr_t pa = h->mag_slots[bin][top] ^ h->mag_key;
			void *p = (void *)pa;
			if (MI_UNLIKELY(((const uint64_t *)p)[1] != mi_free_tag(pa, h->secret_copy)))
				a_crash();
			if (zero_req) {
				memset(p, 0, req_n < 16UL ? 16UL : req_n);
				return p;
			}
			((uint64_t *)p)[1] = 0;
			if (MI_UNLIKELY(__atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED) != 0))
				return malloc_perturb_tail(p, req_n);
			return p;
		}
	}

	mi_page_t *head = h->pages[bin];
	if (head && (head->free || head->bump_cur < head->bump_end))
		return alloc_from_ready_page(h, bin, head, req_n, zero_req, use_mag);

	mi_page_t *first_checked = 0;
	mi_page_t *p = head;
	while (p && p != first_checked) {
		if (!p->free && p->bump_cur >= p->bump_end)
			page_collect_xthread(p);

		if (p->free || p->bump_cur < p->bump_end) {
			if (p != h->pages[bin]) {
				heap_unlink_page(h, bin, p);
				heap_link_page_front(h, bin, p);
			}
			return alloc_from_ready_page(h, bin, p, req_n, zero_req, use_mag);
		}

		if (!first_checked) first_checked = p;
		mi_page_t *nxt = p->next;
		heap_move_page_back(h, bin, p);
		p = nxt;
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
	if (n > MI_MAX_SEG_OBJ_SIZE || (mthresh > 0 && mthresh < MI_MAX_SEG_OBJ_SIZE && n >= mthresh))
		return alloc_huge(n, MI_ALIGN_UNIT, zero_req);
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
			bin = small_w2bin[(n + 255UL) >> 8] + 16;
		} else {
			return malloc_large_or_init(h, n, 0);
		}

		if (MI_UNLIKELY(__atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) != 0))
			return malloc_bin_slow(h, bin, n, 0);

		uint32_t top = h->mag_hdr[bin].top;
		if (MI_LIKELY(top > 0)) {
			top--;
			h->mag_hdr[bin].top = (uint16_t)top;
			uintptr_t pa = h->mag_slots[bin][top] ^ h->mag_key;
			void *p = (void *)pa;
			if (MI_UNLIKELY(((const uint64_t *)p)[1] != mi_free_tag(pa, h->secret_copy)))
				a_crash();
			((uint64_t *)p)[1] = 0;
			return p;
		}
		return malloc_bin_slow(h, bin, n, 0);
	}
	return malloc_large_or_init(0, n, 0);
}

static __attribute__((__noinline__)) void *calloc_zero_tail(void *p, size_t n)
{
	return memset(p, 0, n);
}

hidden void *__libc_calloc_impl(size_t n)
{
	mi_heap_t *h = mi_tls_heap();
	if (MI_LIKELY(h != 0 && n <= MI_MED_DIRECT_MAX)) {
		int bin = (n <= MI_SMALL_DIRECT_MAX)
			? small_w2bin[(n + 15UL) >> 4]
			: small_w2bin[(n + 255UL) >> 8] + 16;

		if (MI_UNLIKELY(__atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) != 0))
			return malloc_bin_slow(h, bin, n, 1);

		uint32_t top = h->mag_hdr[bin].top;
		if (MI_LIKELY(top > 0)) {
			top--;
			h->mag_hdr[bin].top = (uint16_t)top;
			uintptr_t pa = h->mag_slots[bin][top] ^ h->mag_key;
			void *p = (void *)pa;
			if (MI_UNLIKELY(((const uint64_t *)p)[1] != mi_free_tag(pa, h->secret_copy)))
				a_crash();
			if (n <= 64UL) {
				uint64_t *w = (uint64_t *)p;
				w[0] = 0; w[1] = 0;
				if (n > 16UL) {
					w[2] = 0; w[3] = 0;
					if (n > 32UL) {
						w[4] = 0; w[5] = 0;
						if (n > 48UL) { w[6] = 0; w[7] = 0; }
					}
				}
				return p;
			}
			return calloc_zero_tail(p, n);
		}
		return malloc_bin_slow(h, bin, n, 1);
	}
	return malloc_large_or_init(h, n, 1);
}

static void xfree_publish_mask(mi_page_t *page, uint32_t word_idx, uint64_t mask, uint32_t count)
{
	__atomic_add_fetch(&page->xfree_inflight, 1, __ATOMIC_ACQUIRE);
	uint64_t prev = __atomic_fetch_or(&page->xfree_bmap[word_idx], mask, __ATOMIC_RELEASE);
	if (MI_UNLIKELY((prev & mask) != 0))
		a_crash();
	__atomic_fetch_or(&page->xfree_summary, UINT64_C(1) << word_idx, __ATOMIC_SEQ_CST);
	int was_abandoned = (__atomic_load_n(&page->owner_heap, __ATOMIC_SEQ_CST) == MI_OWNER_ABANDONED);
	__atomic_sub_fetch(&page->xfree_inflight, 1, __ATOMIC_RELEASE);

	if (MI_UNLIKELY(was_abandoned)) {
		uint32_t ops = __atomic_fetch_add(&g_abandoned_free_ops, count, __ATOMIC_RELAXED) + count;
		if (ops >= 32) {
			__atomic_store_n(&g_abandoned_free_ops, 0, __ATOMIC_RELAXED);
			__minano_reclaim_abandoned(0);
		}
	}
}

static void flush_remote_batch_slot(mi_remote_batch_t *b)
{
	if (!b->mask) return;
	xfree_publish_mask(b->page, b->word_idx, b->mask, b->count);
	b->page = 0;
	b->mask = 0;
	b->word_idx = 0;
	b->count = 0;
}

hidden void __minano_flush_thread_batches(mi_heap_t *h)
{
	if (!h) return;
	for (size_t i = 0; i < MI_REMOTE_BATCH_SLOTS; i++) {
		if (h->remote_batch[i].mask)
			flush_remote_batch_slot(&h->remote_batch[i]);
	}
}

static void free_owner_empty_page(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page)
{
	int bin = page->bin;
	if (h->pages[bin] == page && !page->next)
		return;
	if (!page_drain_and_can_release(page))
		return;
	heap_unlink_page(h, bin, page);
	segment_release_page_slices(seg, page);
	if (seg->used_slices == 0 && h->seg_count > 1) {
		seg_lock();
		heap_remove_segment_locked(h, seg);
		seg_unlock();
		release_empty_segment(seg);
	}
}

static void return_slot_to_page(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page, void *p, uint32_t idx, int already_tagged)
{
	uintptr_t owner = __atomic_load_n(&page->owner_heap, __ATOMIC_ACQUIRE);
	if (MI_UNLIKELY(owner == MI_OWNER_FREE))
		a_crash();

	uint32_t w = idx >> 6;
	uint64_t bit = UINT64_C(1) << (idx & 63);

	if (h && (uintptr_t)h == owner) {
		if (MI_UNLIKELY(__atomic_load_n(&page->xfree_bmap[w], __ATOMIC_ACQUIRE) & bit))
			a_crash();
		if (MI_UNLIKELY(!(page->owner_bmap[w] & bit)))
			a_crash();
		int was_empty_free = (page->free == 0);
		page->owner_bmap[w] &= ~bit;
		*(uint64_t *)p = mi_enc_slot((uintptr_t)page->free, idx, p, page->xor_key);
		if (!already_tagged)
			((uint64_t *)p)[1] = mi_free_tag((uintptr_t)p, h->secret_copy);
		page->free = p;
		if (MI_UNLIKELY(--page->used == 0 && page != h->pages[page->bin])) {
			free_owner_empty_page(h, seg, page);
		} else if (was_empty_free && page != h->pages[page->bin]) {
			int bin = page->bin;
			heap_unlink_page(h, bin, page);
			heap_link_page_front(h, bin, page);
		}
		return;
	}

	/* Remote / abandoned free: zero writes to p when !already_tagged (no cross-core RFO!) */
	if (MI_UNLIKELY(__atomic_load_n(&page->xfree_bmap[w], __ATOMIC_ACQUIRE) & bit))
		a_crash();

	if (h && owner != MI_OWNER_ABANDONED && page->capacity >= 64) {
		size_t slot = ((((uintptr_t)page >> 7) ^ ((uintptr_t)w * 13UL)) & (MI_REMOTE_BATCH_SLOTS - 1));
		mi_remote_batch_t *b = &h->remote_batch[slot];
		if (b->page == page && b->word_idx == w) {
			if (MI_UNLIKELY(b->mask & bit))
				a_crash();
			b->mask |= bit;
			if (++b->count >= MI_REMOTE_BATCH_MAX)
				flush_remote_batch_slot(b);
			return;
		}
		if (b->mask)
			flush_remote_batch_slot(b);
		b->mask = 0;
		__atomic_signal_fence(__ATOMIC_RELEASE);
		b->page = page;
		b->word_idx = w;
		__atomic_signal_fence(__ATOMIC_RELEASE);
		b->mask = bit;
		b->count = 1;
		return;
	}

	xfree_publish_mask(page, w, bit, 1);
}

static __attribute__((__noinline__)) void flush_mag_entries(mi_heap_t *h, int bin, uint32_t keep)
{
	uintptr_t *slots = h->mag_slots[bin];
	uint32_t top = h->mag_hdr[bin].top;
	uint64_t mkey = h->mag_key;
	uint64_t secret = h->secret_copy;

	while (top > keep) {
		--top;
		h->mag_hdr[bin].top = (uint16_t)top;
		__atomic_signal_fence(__ATOMIC_RELEASE);
		uintptr_t pa = slots[top] ^ mkey;
		void *p = (void *)pa;
		if (MI_UNLIKELY(((const uint64_t *)p)[1] != mi_free_tag(pa, secret)))
			a_crash();

		mi_segment_t *seg = (mi_segment_t *)(pa & MI_SEG_MASK);
		size_t slice_idx = (pa & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
		mi_page_t *page = &seg->pages[slice_idx];
		page -= page->lead_offset;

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

static __attribute__((__noinline__)) void free_mag_miss_or_slow(mi_heap_t *h, mi_segment_t *seg, mi_page_t *page, void *p, uint32_t idx, uint64_t tag)
{
	int pb = __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED);
	if (pb) {
		memset(p, (unsigned char)pb, page->stride);
		__atomic_store_n(&((uint64_t *)p)[1], tag, __ATOMIC_RELEASE);
	}

	int bin = page->bin;
	if (bin < MI_MAG_BINS) {
		uint32_t cap = h->mag_hdr[bin].cap;
		if (cap > 0) {
			if (!pb)
				__atomic_store_n(&((uint64_t *)p)[1], tag, __ATOMIC_RELEASE);
			flush_mag_entries(h, bin, cap >> 1);
			uint32_t top = h->mag_hdr[bin].top;
			h->mag_slots[bin][top] = (uintptr_t)p ^ h->mag_key;
			h->mag_hdr[bin].top = (uint16_t)(top + 1);
			return;
		}
	}

	/* Pure consumer thread (cap == 0) or bin >= MI_MAG_BINS: avoid writing to p unless pb != 0! */
	return_slot_to_page(h, seg, page, p, idx, pb ? 1 : 0);
}

static __attribute__((__noinline__)) void free_no_tls_slow(void *p)
{
	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & 15UL) != 0 || (v >> 47) != 0))
		a_crash();

	uint64_t *bmap = __minano_seg_bmap;
	size_t seg_idx = v >> MI_SEG_SHIFT;
	if (!bmap || !((__atomic_load_n(&bmap[seg_idx >> 6], __ATOMIC_RELAXED) >> (seg_idx & 63)) & 1U)) {
		free_non_seg(p);
		return;
	}

	mi_segment_t *seg = (mi_segment_t *)(v & MI_SEG_MASK);
	size_t slice_idx = (v & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
	if (MI_UNLIKELY(slice_idx == 0))
		a_crash();
	mi_page_t *page = &seg->pages[slice_idx];
	page -= page->lead_offset;

	uint64_t rel = v - page->data_start;
	uint64_t idx = mi_rotr64(rel, page->shift) * page->inv64_odd;
	if (MI_UNLIKELY(idx >= __atomic_load_n(&page->capacity, __ATOMIC_ACQUIRE)))
		a_crash();
	uint64_t bit = UINT64_C(1) << (idx & 63);
	if (MI_UNLIKELY(!(__atomic_load_n(&page->owner_bmap[idx >> 6], __ATOMIC_RELAXED) & bit)))
		a_crash();

	mi_heap_t *h = get_or_init_heap();
	uint64_t secret = h ? h->secret_copy : __minano_secret;
	uint64_t tag = mi_free_tag(v, secret);
	if (MI_UNLIKELY(__atomic_load_n(&((const uint64_t *)p)[1], __ATOMIC_ACQUIRE) == tag))
		a_crash();

	if (h) {
		free_mag_miss_or_slow(h, seg, page, p, (uint32_t)idx, tag);
		return;
	}
	int pb = __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED);
	if (pb) {
		memset(p, (unsigned char)pb, page->stride);
		__atomic_store_n(&((uint64_t *)p)[1], tag, __ATOMIC_RELEASE);
	}
	return_slot_to_page(0, seg, page, p, (uint32_t)idx, pb ? 1 : 0);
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
	if (MI_UNLIKELY(seg_base != h->fast_seg)) {
		uint64_t *bmap = __minano_seg_bmap;
		size_t seg_idx = v >> MI_SEG_SHIFT;
		if (MI_UNLIKELY((v >> 47) != 0 || !bmap ||
		                !((__atomic_load_n(&bmap[seg_idx >> 6], __ATOMIC_RELAXED) >> (seg_idx & 63)) & 1U))) {
			free_non_seg(p);
			return;
		}
		if (__atomic_load_n(&seg->owner_heap, __ATOMIC_RELAXED) == (uintptr_t)h)
			h->fast_seg = seg_base;
	}

	size_t slice_idx = (v & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
	if (MI_UNLIKELY(slice_idx == 0))
		a_crash();

	mi_page_t *page = &seg->pages[slice_idx];
	page -= page->lead_offset;

	uint64_t rel = v - page->data_start;
	uint64_t idx = mi_rotr64(rel, page->shift) * page->inv64_odd;
	if (MI_UNLIKELY(idx >= __atomic_load_n(&page->capacity, __ATOMIC_ACQUIRE)))
		a_crash();

	uint64_t bit = UINT64_C(1) << (idx & 63);
	if (MI_UNLIKELY(!(__atomic_load_n(&page->owner_bmap[idx >> 6], __ATOMIC_RELAXED) & bit)))
		a_crash();

	uint64_t tag = mi_free_tag(v, h->secret_copy);
	if (MI_UNLIKELY(__atomic_load_n(&((const uint64_t *)p)[1], __ATOMIC_ACQUIRE) == tag))
		a_crash();

	int bin = page->bin;
	if (MI_LIKELY(bin < MI_MAG_BINS && __atomic_load_n(&__minano_slow_flags, __ATOMIC_RELAXED) == 0)) {
		uint32_t top = h->mag_hdr[bin].top;
		uint32_t cap = h->mag_hdr[bin].cap;
		if (MI_LIKELY(top < cap)) {
			__atomic_store_n(&((uint64_t *)p)[1], tag, __ATOMIC_RELEASE);
			h->mag_slots[bin][top] = v ^ h->mag_key;
			h->mag_hdr[bin].top = (uint16_t)(top + 1);
			return;
		}
	}

	free_mag_miss_or_slow(h, seg, page, p, (uint32_t)idx, tag);
}

static inline size_t validate_seg_live_ptr(uintptr_t v)
{
	mi_segment_t *seg = (mi_segment_t *)(v & MI_SEG_MASK);
	size_t slice_idx = (v & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
	if (MI_UNLIKELY(slice_idx == 0))
		a_crash();
	mi_page_t *page = &seg->pages[slice_idx];
	page -= page->lead_offset;
	uint64_t rel = v - page->data_start;
	uint64_t idx = mi_rotr64(rel, page->shift) * page->inv64_odd;
	if (MI_UNLIKELY(idx >= __atomic_load_n(&page->capacity, __ATOMIC_ACQUIRE)))
		a_crash();
	uint64_t bit = UINT64_C(1) << (idx & 63);
	if (MI_UNLIKELY(!(__atomic_load_n(&page->owner_bmap[idx >> 6], __ATOMIC_RELAXED) & bit)))
		a_crash();
	if (MI_UNLIKELY(__atomic_load_n(&page->xfree_bmap[idx >> 6], __ATOMIC_ACQUIRE) & bit))
		a_crash();
	if (MI_UNLIKELY(__atomic_load_n(&((const uint64_t *)v)[1], __ATOMIC_ACQUIRE) == mi_free_tag(v, __minano_secret)))
		a_crash();
	return page->stride;
}

size_t malloc_usable_size(void *p)
{
	if (!p) return 0;
	uintptr_t v = (uintptr_t)p;
	if (MI_UNLIKELY((v & 15UL) != 0 || (v >> 47) != 0))
		a_crash();

	uint64_t *bmap = __minano_seg_bmap;
	size_t seg_idx = v >> MI_SEG_SHIFT;
	if (MI_LIKELY(bmap && ((__atomic_load_n(&bmap[seg_idx >> 6], __ATOMIC_RELAXED) >> (seg_idx & 63)) & 1U)))
		return validate_seg_live_ptr(v);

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

	if (n > MI_MAX_SEG_OBJ_SIZE) {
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
	if (MI_UNLIKELY((v & 15UL) != 0 || (v >> 47) != 0))
		a_crash();

	uint64_t *bmap = __minano_seg_bmap;
	size_t seg_idx = v >> MI_SEG_SHIFT;
	if (MI_LIKELY(bmap && ((__atomic_load_n(&bmap[seg_idx >> 6], __ATOMIC_RELAXED) >> (seg_idx & 63)) & 1U))) {
		size_t old_cap = validate_seg_live_ptr(v);
		if (n <= old_cap && (old_cap <= 64UL || n >= (old_cap >> 1)))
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

	if (align <= MI_SLICE_SIZE && len <= MI_MAX_SEG_OBJ_SIZE) {
		size_t req = len > align ? len : align;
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
					h->mag_hdr[bin].top = (uint16_t)top;
					uintptr_t pa = h->mag_slots[bin][top] ^ h->mag_key;
					void *p = (void *)pa;
					if (MI_UNLIKELY(((const uint64_t *)p)[1] != mi_free_tag(pa, h->secret_copy)))
						a_crash();
					((uint64_t *)p)[1] = 0;
					return p;
				}
			}
			return malloc_bin_slow(h, bin, len, 0);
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
	if ((v & 4095UL) != 0 || (v >> 47) != 0 || !__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		return 0;
	uint64_t *bmap = __minano_seg_bmap;
	size_t seg_idx = v >> MI_SEG_SHIFT;
	if (bmap && ((__atomic_load_n(&bmap[seg_idx >> 6], __ATOMIC_RELAXED) >> (seg_idx & 63)) & 1U))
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
	__minano_flush_thread_batches(h);

	self->malloc_tls = 0;
	h->fast_seg = UINTPTR_MAX;

	for (mi_segment_t *sseg = h->seg_head; sseg; sseg = sseg->next) {
		for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
			if (sseg->free_slices & (1U << s)) {
				s++;
				continue;
			}
			mi_page_t *p = &sseg->pages[s];
			unsigned k = p->slice_cnt;
			p->prev = p->next = 0;
			p->in_bin = 0;
			__atomic_store_n(&p->owner_heap, MI_OWNER_ABANDONED, __ATOMIC_SEQ_CST);
			if (page_drain_and_can_release(p))
				segment_release_page_slices(sseg, p);
			s += k;
		}
	}

	mi_segment_t *empty_segs = 0;

	seg_lock();
	mi_segment_t *seg = h->seg_head;
	h->seg_head = 0;
	h->seg_count = 0;
	while (seg) {
		mi_segment_t *next_seg = seg->next;
		seg->prev = seg->next = 0;
		if (seg->used_slices == 0) {
			seg->next = empty_segs;
			empty_segs = seg;
		} else {
			seg->owner_heap = MI_OWNER_ABANDONED;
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

	while (empty_segs) {
		mi_segment_t *nxt = empty_segs->next;
		empty_segs->next = 0;
		release_empty_segment(empty_segs);
		empty_segs = nxt;
	}
}

hidden void __minano_trim_heap_pages(mi_heap_t *h, size_t *trimmed_bytes)
{
	if (!h) return;
	for (int b = 0; b < MI_MAG_BINS; b++) {
		if (h->mag_hdr[b].top)
			flush_mag_entries(h, b, 0);
	}
	__minano_flush_thread_batches(h);

	mi_segment_t *seg = h->seg_head;
	while (seg) {
		mi_segment_t *next_seg = seg->next;
		for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
			if (seg->free_slices & (1U << s)) {
				s++;
				continue;
			}
			mi_page_t *p = &seg->pages[s];
			unsigned k = p->slice_cnt;
			if (page_drain_and_can_release(p)) {
				heap_unlink_page(h, p->bin, p);
				segment_release_page_slices(seg, p);
			}
			s += k;
		}

		uint32_t purge_mask = seg->free_slices & seg->dirty_slices;
		while (purge_mask) {
			unsigned s = (unsigned)__builtin_ctz(purge_mask);
			if (__madvise((unsigned char *)seg + ((size_t)s << MI_SLICE_SHIFT), MI_SLICE_SIZE, MADV_DONTNEED) == 0) {
				if (trimmed_bytes) *trimmed_bytes += MI_SLICE_SIZE;
			}
			purge_mask &= purge_mask - 1u;
		}
		seg->dirty_slices &= ~seg->free_slices;

		if (seg->used_slices == 0) {
			seg_lock();
			heap_remove_segment_locked(h, seg);
			seg_bmap_clear((uintptr_t)seg);
			seg_all_remove(seg);
			seg_unlock();
			if (__munmap(seg, MI_SEG_SIZE) == 0 && trimmed_bytes)
				*trimmed_bytes += MI_SEG_SIZE;
		}
		seg = next_seg;
	}
}

hidden void __minano_trim_free_heaps(size_t *trimmed_bytes)
{
	size_t alloc_sz = (sizeof(mi_heap_t) + 4095UL) & ~4095UL;
	for (;;) {
		mi_heap_t *batch[16];
		size_t n = 0;
		seg_lock();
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
		seg_unlock();
		if (!n) break;
		for (size_t i = 0; i < n; i++) {
			if (__munmap(batch[i], alloc_sz) == 0 && trimmed_bytes)
				*trimmed_bytes += alloc_sz;
		}
	}
}

static void fork_salvage_vanished_heap(mi_heap_t *cur)
{
	uint64_t *sbmap = __minano_seg_bmap;
	if (sbmap) {
		for (size_t i = 0; i < MI_REMOTE_BATCH_SLOTS; i++) {
			uint64_t m = cur->remote_batch[i].mask;
			mi_page_t *bp = cur->remote_batch[i].page;
			uint32_t w = cur->remote_batch[i].word_idx;
			if (!m || !bp || w >= 64U) continue;
			uintptr_t bv = (uintptr_t)bp;
			if ((bv >> 47) != 0) continue;
			size_t sidx = bv >> MI_SEG_SHIFT;
			if (!((sbmap[sidx >> 6] >> (sidx & 63)) & 1U)) continue;
			mi_segment_t *bseg = (mi_segment_t *)(bv & MI_SEG_MASK);
			size_t p_off = (size_t)((bv - (uintptr_t)bseg->pages) / sizeof(mi_page_t));
			if (p_off < 1 || p_off >= MI_SLICES_PER_SEG || (bseg->free_slices & (1U << p_off)))
				continue;
			if (&bseg->pages[p_off] != bp || bp->lead_offset != 0 || ((uint64_t)w << 6) >= bp->capacity)
				continue;
			uint64_t valid = m & bp->owner_bmap[w] & ~bp->xfree_bmap[w];
			if (valid) {
				bp->xfree_bmap[w] |= valid;
				bp->xfree_summary |= (UINT64_C(1) << w);
			}
		}

		uint64_t mkey = cur->mag_key;
		uint64_t secret = __minano_secret;
		for (int b = 0; b < MI_MAG_BINS; b++) {
			uint32_t top = cur->mag_hdr[b].top;
			if (top > MI_MAG_SLOTS) top = MI_MAG_SLOTS;
			for (uint32_t ti = 0; ti < top; ti++) {
				uintptr_t pa = cur->mag_slots[b][ti] ^ mkey;
				if ((pa & 15UL) != 0 || (pa >> 47) != 0) continue;
				size_t sidx = pa >> MI_SEG_SHIFT;
				if (!((sbmap[sidx >> 6] >> (sidx & 63)) & 1U)) continue;
				mi_segment_t *seg = (mi_segment_t *)(pa & MI_SEG_MASK);
				size_t slice_idx = (pa & (MI_SEG_SIZE - 1UL)) >> MI_SLICE_SHIFT;
				if (slice_idx == 0 || (seg->free_slices & (1U << slice_idx))) continue;
				mi_page_t *page = &seg->pages[slice_idx];
				if (page->lead_offset >= slice_idx) continue;
				page -= page->lead_offset;
				if (!page->capacity || (pa - page->data_start) >= page->data_len) continue;
				uint64_t idx = mi_rotr64(pa - page->data_start, page->shift) * page->inv64_odd;
				if (idx >= page->capacity) continue;
				if (((const uint64_t *)pa)[1] != mi_free_tag(pa, secret)) continue;
				uint32_t w = (uint32_t)(idx >> 6);
				uint64_t bit = UINT64_C(1) << (idx & 63);
				if ((page->owner_bmap[w] & bit) && !(page->xfree_bmap[w] & bit)) {
					page->xfree_bmap[w] |= bit;
					page->xfree_summary |= (UINT64_C(1) << w);
				}
			}
		}
	}
}

void __malloc_atfork(int who)
{
	if (who < 0) {
		seg_lock();
		huge_lock();
	} else if (who == 0) {
		huge_unlock();
		seg_unlock();
	} else {
		/* Child after fork (single-threaded): reset locks, clear any vanished
		 * inflight counters, and transition vanished heaps' segments/pages */
		__minano_huge_lock[0] = 0;
		__minano_seg_lock[0] = 0;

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
		if (self_h)
			__minano_flush_thread_batches(self_h);

		for (mi_heap_t *h = g_active_heaps; h; h = h->next_heap) {
			if (h != self_h)
				fork_salvage_vanished_heap(h);
		}

		mi_segment_t *empty_segs = 0;
		mi_heap_t *cur = g_active_heaps;
		g_active_heaps = 0;

		while (cur) {
			mi_heap_t *next_h = cur->next_heap;
			if (cur == self_h) {
				cur->prev_heap = 0;
				cur->next_heap = 0;
				g_active_heaps = cur;
			} else {
				mi_segment_t *seg = cur->seg_head;
				cur->seg_head = 0;
				cur->seg_count = 0;
				while (seg) {
					mi_segment_t *next_seg = seg->next;
					for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
						if (seg->free_slices & (1U << s)) {
							s++;
							continue;
						}
						mi_page_t *p = &seg->pages[s];
						unsigned k = p->slice_cnt ? p->slice_cnt : 1;
						p->prev = p->next = 0;
						p->in_bin = 0;
						__atomic_store_n(&p->owner_heap, MI_OWNER_ABANDONED, __ATOMIC_RELAXED);
						page_collect_xthread(p);
						if (p->used == 0)
							segment_release_page_slices(seg, p);
						s += k;
					}
					if (seg->used_slices == 0) {
						seg->prev = 0;
						seg->next = empty_segs;
						empty_segs = seg;
					} else {
						seg->owner_heap = MI_OWNER_ABANDONED;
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

		while (empty_segs) {
			mi_segment_t *nxt = empty_segs->next;
			empty_segs->next = 0;
			release_empty_segment(empty_segs);
			empty_segs = nxt;
		}
	}
}
