#ifndef MINANO_H
#define MINANO_H

#include <stddef.h>
#include <stdint.h>
#include <limits.h>
#include <errno.h>
#include <string.h>
#include <sys/mman.h>
#include "atomic.h"
#include "syscall.h"
#include "libc.h"
#include "lock.h"
#include "pthread_impl.h"
#include "dynlink.h"
#include "fork_impl.h"

#define MI_LIKELY(x)   __builtin_expect(!!(x), 1)
#define MI_UNLIKELY(x) __builtin_expect(!!(x), 0)

#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#endif

#ifndef MADV_NOHUGEPAGE
#define MADV_NOHUGEPAGE 15
#endif

#define MI_ALIGN_UNIT         16UL
#define MI_SEG_SHIFT          21
#define MI_SEG_SIZE           (1UL << MI_SEG_SHIFT)        /* 2 MiB */
#define MI_SEG_MASK           (~(MI_SEG_SIZE - 1UL))
#define MI_SLICE_SHIFT        16
#define MI_SLICE_SIZE         (1UL << MI_SLICE_SHIFT)      /* 64 KiB */
#define MI_SLICES_PER_SEG     32

/* Slice 0 layout (64 KiB total):
 *   0     .. 255   : mi_segment_t header (256 B)
 *   256   .. 6399  : mi_page_t pages[32] (32 * 192 B = 6144 B)
 *   6400  .. 8191  : pad to 8 KiB
 *   8192  .. 24575 : uint64_t owner_bmap[32][64] (16 KiB)
 *   24576 .. 40959 : uint64_t xfree_bmap[32][64] (16 KiB)
 *   40960 .. 65535 : PROT_NONE hardware guard region (24 KiB = 6 OS pages)
 */
#define MI_SEG_BMAP_OFF       8192UL
#define MI_SEG_XBMAP_OFF      24576UL
#define MI_SEG_GUARD_OFF      40960UL
#define MI_SEG_GUARD_LEN      (MI_SLICE_SIZE - MI_SEG_GUARD_OFF)

#define MI_BIN_COUNT          80
#define MI_BIN_LARGE_SPAN     254
#define MI_MAG_BINS           64   /* bins 0..63: 16 B .. 16 KiB */
#define MI_MAG_SLOTS          64
#define MI_SMALL_DIRECT_MAX   1024UL
#define MI_SMALL_DIRECT_LEN   65
#define MI_MED_DIRECT_MAX     16384UL
#define MI_MAX_BIN_OBJ_SIZE   65536UL
#define MI_MAX_SPAN_SLICES    31U
#define MI_MAX_SPAN_OBJ_SIZE  ((size_t)MI_MAX_SPAN_SLICES << MI_SLICE_SHIFT) /* 1984 KiB */
#define MI_MAX_SEG_OBJ_SIZE   MI_MAX_SPAN_OBJ_SIZE

#define MI_HEAP_WARM_EMPTY_SEGS 2U
#define MI_GLOBAL_WARM_SEGS     2U
#define MI_GLOBAL_WARM_BUDGET   16U
#define MI_GLOBAL_MAX_FREE_SEGS 16U

#define MI_XFREE_NORMAL       0U
#define MI_XFREE_FULL         1U
#define MI_XFREE_QUEUED       2U

#if UINTPTR_MAX > UINT32_MAX
#define MI_PTR_64             1
#define MI_BMAP_BITS          64U
#define MI_BMAP_SHIFT         6U
#define MI_BMAP_MASK          63U
#define MI_SUM_GROUP_SHIFT    0U
#define MI_SUM_GROUP_WORDS    1U
#define MI_SEG_VA_BITS        56U
#define MI_SEG_L2_BITS        17U
#define MI_SEG_L1_SHIFT       (MI_SEG_SHIFT + MI_SEG_L2_BITS)
#define MI_SEG_L1_LEN         (1UL << (MI_SEG_VA_BITS - MI_SEG_L1_SHIFT))
#define MI_SEG_L1_BYTES       (MI_SEG_L1_LEN * sizeof(uintptr_t *))
#define MI_SEG_L2_SEGS        (1UL << MI_SEG_L2_BITS)
#define MI_SEG_L2_MASK        (MI_SEG_L2_SEGS - 1UL)
#define MI_SEG_L2_WORDS       (MI_SEG_L2_SEGS / MI_BMAP_BITS)
#define MI_SEG_L2_BYTES       (MI_SEG_L2_WORDS * sizeof(uintptr_t))
#define MI_SEG_BMAP_BYTES     MI_SEG_L1_BYTES
#define mi_ctz_bmap(x)        ((unsigned)__builtin_ctzll(x))
#define mi_popcnt_bmap(x)     ((uint32_t)__builtin_popcountll(x))
#else
#define MI_PTR_64             0
#define MI_BMAP_BITS          32U
#define MI_BMAP_SHIFT         5U
#define MI_BMAP_MASK          31U
#define MI_SUM_GROUP_SHIFT    2U
#define MI_SUM_GROUP_WORDS    4U
#define MI_SEG_BMAP_BYTES     4096UL
#define mi_ctz_bmap(x)        ((unsigned)__builtin_ctz(x))
#define mi_popcnt_bmap(x)     ((uint32_t)__builtin_popcount(x))
#endif

typedef uintptr_t mi_bmap_t;
#if MI_PTR_64
typedef mi_bmap_t *mi_seg_bmap_root_t;
#else
typedef mi_bmap_t mi_seg_bmap_root_t;
#endif
#define MI_BMAP_ONE           ((mi_bmap_t)1)
#define MI_SLICE_BMAP_WORDS   (4096U / MI_BMAP_BITS)

#define MI_OWNER_FREE         ((uintptr_t)0)
#define MI_OWNER_ABANDONED    ((uintptr_t)1)

#define MI_INV64_1            UINT64_C(0x0000000000000001)
#define MI_INV64_3            UINT64_C(0xaaaaaaaaaaaaaaab)
#define MI_INV64_5            UINT64_C(0xcccccccccccccccd)
#define MI_INV64_7            UINT64_C(0x6db6db6db6db6db7)
#define MI_INV64_9            UINT64_C(0x8e38e38e38e38e39)
#define MI_INV64_11           UINT64_C(0x2e8ba2e8ba2e8ba3)
#define MI_INV64_13           UINT64_C(0x4ec4ec4ec4ec4ec5)
#define MI_INV64_15           UINT64_C(0xeeeeeeeeeeeeeeef)

typedef char mi_chk_inv1[(uint64_t)(UINT64_C(1) * MI_INV64_1) == UINT64_C(1) ? 1 : -1];
typedef char mi_chk_inv3[(uint64_t)(UINT64_C(3) * MI_INV64_3) == UINT64_C(1) ? 1 : -1];
typedef char mi_chk_inv5[(uint64_t)(UINT64_C(5) * MI_INV64_5) == UINT64_C(1) ? 1 : -1];
typedef char mi_chk_inv7[(uint64_t)(UINT64_C(7) * MI_INV64_7) == UINT64_C(1) ? 1 : -1];
typedef char mi_chk_inv9[(uint64_t)(UINT64_C(9) * MI_INV64_9) == UINT64_C(1) ? 1 : -1];
typedef char mi_chk_inv11[(uint64_t)(UINT64_C(11) * MI_INV64_11) == UINT64_C(1) ? 1 : -1];
typedef char mi_chk_inv13[(uint64_t)(UINT64_C(13) * MI_INV64_13) == UINT64_C(1) ? 1 : -1];
typedef char mi_chk_inv15[(uint64_t)(UINT64_C(15) * MI_INV64_15) == UINT64_C(1) ? 1 : -1];

struct mi_segment;
struct mi_heap;

typedef struct mi_page {
	/* Cache Line 0: Strictly owner-private RW hot fields (64 bytes) */
	void *free;
	uintptr_t bump_cur;
	uintptr_t bump_end;
	uint64_t xor_key;
	struct mi_page *next;
	struct mi_page *prev;
	uint32_t used;
	uint16_t bump_idx;
	uint8_t is_zero;
	uint8_t in_bin;

	/* Cache Line 1: Immutable page geometry & bmap ptrs (Shared S across all L1d caches) */
	uintptr_t data_start __attribute__((__aligned__(64)));
	size_t data_len;
	size_t stride;
	uint64_t inv64_odd;
	mi_bmap_t *xfree_bmap;
	mi_bmap_t *owner_bmap;
	uintptr_t owner_heap;
	uint32_t capacity;
	uint8_t shift;
	uint8_t bin;
	uint8_t slice_cnt;
	uint8_t lead_offset;

	/* Cache Line 2: Wait-free remote-free word summary mask, inflight guard & full-page state */
	mi_bmap_t xfree_summary __attribute__((__aligned__(64)));
	uintptr_t xfree_inflight;
	struct mi_page *xfree_next;
	uint32_t xfree_state;
} __attribute__((__aligned__(64))) mi_page_t;

typedef char mi_chk_page_sz[sizeof(mi_page_t) == 192 ? 1 : -1];
typedef char mi_chk_page_l1[offsetof(mi_page_t, data_start) == 64 ? 1 : -1];
typedef char mi_chk_page_l2[offsetof(mi_page_t, xfree_summary) == 128 ? 1 : -1];

typedef struct mi_segment {
	uint64_t cookie;
	uintptr_t owner_heap;
	struct mi_segment *next;
	struct mi_segment *prev;
	struct mi_segment *all_next;
	struct mi_segment *all_prev;
	struct mi_segment *avail_next;
	struct mi_segment *avail_prev;
	uint32_t free_slices;
	uint32_t dirty_slices;
	uint32_t used_slices;
	uint32_t abandoned_ops;
	size_t map_base;
	size_t map_size;
	uint8_t is_warm_empty;
	uint8_t avail_bin;
	mi_page_t pages[MI_SLICES_PER_SEG] __attribute__((__aligned__(256)));
} __attribute__((__aligned__(256))) mi_segment_t;

typedef char mi_chk_seg_pages[offsetof(mi_segment_t, pages) == 256 ? 1 : -1];
typedef char mi_chk_seg_end[sizeof(mi_segment_t) <= MI_SEG_BMAP_OFF ? 1 : -1];

typedef struct {
	uint16_t top;
	uint16_t cap;
} mi_mag_hdr_t;

typedef struct mi_heap {
	/* Cache Line 0: ultra-hot keys, fast_seg TLB, and bins 0..7 magazine headers */
	uint64_t secret_copy;
	uint64_t rng_state;
	uintptr_t mag_key;
	uintptr_t fast_seg;
	mi_mag_hdr_t mag_hdr[MI_MAG_BINS] __attribute__((__aligned__(32)));
	uint32_t seg_count;
	uint32_t avail_mask;
	volatile int slice_lock[1];
	uint8_t need_trim;
	mi_segment_t *seg_head;
	mi_segment_t *cur_seg;
	mi_segment_t *avail_bins[MI_SLICES_PER_SEG];
	struct mi_heap *next_heap;
	struct mi_heap *prev_heap;
	mi_page_t *pages[MI_BIN_COUNT];
	mi_page_t *pages_tail[MI_BIN_COUNT];
	mi_page_t *delayed_xfree __attribute__((__aligned__(64)));
	mi_page_t *delayed_xfree_spans;
	uintptr_t mag_slots[MI_MAG_BINS][MI_MAG_SLOTS] __attribute__((__aligned__(64)));
} __attribute__((__aligned__(64))) mi_heap_t;

typedef char mi_chk_heap_l0[offsetof(mi_heap_t, mag_hdr) == 32 ? 1 : -1];
typedef char mi_chk_heap_slots[(offsetof(mi_heap_t, mag_slots) & 63) == 0 ? 1 : -1];

typedef struct mi_huge {
	uintptr_t user_ptr;
	size_t user_size;
	uintptr_t map_base;
	size_t map_size;
	uint64_t cookie;
	struct mi_huge *next;
	struct mi_huge *prev;
} mi_huge_t;

struct mi_tunings {
	size_t trim_threshold;
	size_t top_pad;
	size_t mmap_threshold;
	int mmap_max;
	int check_action;
	size_t arena_test;
	size_t arena_max;
	size_t mxfast;
	int init;
};

extern hidden mi_seg_bmap_root_t *__minano_seg_bmap;
extern hidden volatile int __minano_heaps_lock[1];
extern hidden volatile int __minano_seg_lock[1];
extern hidden volatile int __minano_huge_lock[1];
extern hidden uint64_t __minano_secret;
extern hidden int __minano_init_done;
extern hidden int __minano_perturb;
extern hidden uint8_t __minano_slow_flags;
extern hidden mi_segment_t *__minano_all_segs;
extern hidden mi_segment_t *__minano_free_segs;
extern hidden size_t __minano_free_seg_cnt;
extern hidden size_t __minano_warm_seg_cnt;
extern hidden size_t __minano_heap_warm_segs;
extern hidden mi_segment_t *__minano_abandoned_segs;
extern hidden size_t __minano_huge_cur_cnt;
extern hidden size_t __minano_huge_cur_bytes;
extern hidden size_t __minano_huge_max_cnt;
extern hidden size_t __minano_huge_max_bytes;
extern hidden size_t __minano_sys_max_bytes;
extern hidden struct mi_tunings __minano_tune;
extern hidden const uint32_t __minano_bin_strides[MI_BIN_COUNT];

static inline void mi_heaps_lock(void)   { LOCK(__minano_heaps_lock); }
static inline void mi_heaps_unlock(void) { UNLOCK(__minano_heaps_lock); }
static inline void mi_seg_lock(void)     { LOCK(__minano_seg_lock); }
static inline void mi_seg_unlock(void)   { UNLOCK(__minano_seg_lock); }
static inline void mi_huge_lock(void)    { LOCK(__minano_huge_lock); }
static inline void mi_huge_unlock(void)  { UNLOCK(__minano_huge_lock); }

struct mallinfo2;
hidden void __minano_global_init(void);
hidden void __minano_ensure_tune(void);
hidden int __minano_seg_bmap_set(uintptr_t seg_addr);
hidden void __minano_reclaim_abandoned(mi_heap_t *adopt_heap, int purge_dirty, size_t *trimmed_bytes);
hidden void __minano_trim_heap_pages(mi_heap_t *h, size_t *trimmed_bytes);
hidden void __minano_trim_other_heaps(mi_heap_t *caller, size_t *trimmed_bytes);
hidden void __minano_trim_free_heaps(size_t *trimmed_bytes);
hidden void __minano_collect_stats(struct mallinfo2 *mi_out, size_t *bin_cnt, size_t *bin_bytes, size_t *sys_max_out);

static inline uint64_t mi_splitmix64(uint64_t *state)
{
	uint64_t z = (*state += UINT64_C(0x9e3779b97f4a7c15));
	z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
	z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
	return z ^ (z >> 31);
}

static inline uint64_t mi_rotl64(uint64_t x, unsigned r)
{
	return (x << r) | (x >> (64 - r));
}

static inline uint64_t mi_rotr64(uint64_t x, unsigned r)
{
	return (x >> r) | (x << (64 - r));
}

static inline int mi_va_can_be_seg(uintptr_t v)
{
#if MI_PTR_64
	return (v >> MI_SEG_VA_BITS) == 0;
#else
	(void)v;
	return 1;
#endif
}

static inline int mi_seg_bmap_test(uintptr_t v)
{
	if (MI_UNLIKELY(!mi_va_can_be_seg(v)))
		return 0;
#if MI_PTR_64
	mi_bmap_t *const *l1 = __atomic_load_n(&__minano_seg_bmap, __ATOMIC_ACQUIRE);
	if (MI_UNLIKELY(!l1))
		return 0;
	const mi_bmap_t *leaf = __atomic_load_n(&l1[v >> MI_SEG_L1_SHIFT], __ATOMIC_ACQUIRE);
	if (MI_UNLIKELY(!leaf))
		return 0;
	size_t l2_idx = (v >> MI_SEG_SHIFT) & MI_SEG_L2_MASK;
	return (int)((__atomic_load_n(&leaf[l2_idx >> MI_BMAP_SHIFT], __ATOMIC_RELAXED) >>
		(l2_idx & MI_BMAP_MASK)) & 1U);
#else
	const mi_bmap_t *bmap = __atomic_load_n(&__minano_seg_bmap, __ATOMIC_ACQUIRE);
	size_t seg_idx = v >> MI_SEG_SHIFT;
	return bmap && ((__atomic_load_n(&bmap[seg_idx >> MI_BMAP_SHIFT], __ATOMIC_RELAXED) >>
		(seg_idx & MI_BMAP_MASK)) & 1U);
#endif
}

static inline void mi_seg_bmap_clear(uintptr_t seg_addr)
{
#if MI_PTR_64
	mi_bmap_t **l1 = __minano_seg_bmap;
	mi_bmap_t *leaf = l1 ? __atomic_load_n(&l1[seg_addr >> MI_SEG_L1_SHIFT], __ATOMIC_RELAXED) : 0;
	if (leaf) {
		size_t l2_idx = (seg_addr >> MI_SEG_SHIFT) & MI_SEG_L2_MASK;
		__atomic_fetch_and(&leaf[l2_idx >> MI_BMAP_SHIFT],
			~(MI_BMAP_ONE << (l2_idx & MI_BMAP_MASK)), __ATOMIC_RELEASE);
	}
#else
	size_t idx = seg_addr >> MI_SEG_SHIFT;
	__atomic_fetch_and(&__minano_seg_bmap[idx >> MI_BMAP_SHIFT],
		~(MI_BMAP_ONE << (idx & MI_BMAP_MASK)), __ATOMIC_RELEASE);
#endif
}

static inline uintptr_t *mi_slot_tag_ptr(void *p)
{
	return (uintptr_t *)((unsigned char *)p + 8);
}

static inline const uintptr_t *mi_slot_tag_cptr(const void *p)
{
	return (const uintptr_t *)((const unsigned char *)p + 8);
}

static inline uintptr_t mi_free_tag(uintptr_t ptr, uint64_t secret)
{
	uint64_t t = mi_rotl64((uint64_t)ptr, 19) ^ secret;
#if MI_PTR_64
	return (uintptr_t)(t | UINT64_C(1));
#else
	return ((uintptr_t)(t ^ (t >> 32))) | (uintptr_t)1U;
#endif
}

static inline uint64_t mi_enc_slot(uintptr_t next, uint32_t idx, const void *slot, uint64_t key)
{
	uintptr_t seg_base = (uintptr_t)slot & MI_SEG_MASK;
	uint32_t next_q = next ? (uint32_t)((next - seg_base) >> 4) : 0U;
	uint64_t raw = ((uint64_t)next_q << 16) | (uint64_t)(uint16_t)idx;
	return mi_rotl64(raw, 17) ^ key ^ ((uintptr_t)slot >> 4);
}

static inline uint64_t mi_dec_slot_raw(uint64_t enc, const void *slot, uint64_t key)
{
	return mi_rotr64(enc ^ key ^ ((uintptr_t)slot >> 4), 17);
}

static inline uintptr_t mi_dec_slot_next(uint64_t raw, const void *slot)
{
	uint64_t next_q = raw >> 16;
	if (MI_UNLIKELY((next_q >> 17) != 0))
		return UINTPTR_MAX;
	return next_q ? (((uintptr_t)slot & MI_SEG_MASK) + ((uintptr_t)next_q << 4)) : 0;
}

static inline mi_bmap_t *mi_seg_owner_bmap(mi_segment_t *seg, size_t slice_idx)
{
	return (mi_bmap_t *)((unsigned char *)seg + MI_SEG_BMAP_OFF + (slice_idx << 9));
}

static inline mi_bmap_t *mi_seg_xfree_bmap(mi_segment_t *seg, size_t slice_idx)
{
	return (mi_bmap_t *)((unsigned char *)seg + MI_SEG_XBMAP_OFF + (slice_idx << 9));
}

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

static inline uint32_t mi_slice_range_mask(unsigned s, unsigned k)
{
	return (uint32_t)(((UINT64_C(1) << k) - 1ULL) << s);
}

static inline int mi_size_to_bin_gt256(size_t n)
{
	uint64_t x = (uint64_t)(n - 1);
	unsigned b = 63u - (unsigned)__builtin_clzll(x);
	unsigned sub = (unsigned)((x >> (b - 3u)) & 7u);
	return (int)(((b - 6u) << 3) + sub);
}

static inline int mi_size_to_bin(size_t n)
{
	if (n <= 256) {
		size_t s = n ? n : 1;
		return (int)((s - 1) >> 4);
	}
	return mi_size_to_bin_gt256(n);
}

#endif
