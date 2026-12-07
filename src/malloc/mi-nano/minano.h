#ifndef MINANO_H
#define MINANO_H

/*
 * mi-nano: hardened thread-caching segment/slice memory allocator
 *
 * Memory hierarchy:
 *   1. Bins 0..79 (16 B .. 64 KiB): 8-step logarithmic size classes carved
 *      from 1, 2, or 4 contiguous 64 KiB slices (mi_page_t) inside 2 MiB
 *      aligned segments (mi_segment_t). Bins 0..63 (16 B .. 16 KiB) cache
 *      recently freed slots in per-thread XOR-encoded TLS magazines.
 *   2. Large spans (MI_BIN_LARGE_SPAN, > 64 KiB .. 1984 KiB): 1..31 contiguous
 *      64 KiB slices inside a 2 MiB segment, indexed in O(1) via each heap's
 *      contiguous-run directory (avail_bins / avail_mask).
 *   3. Huge allocations (> 1984 KiB or >= mmap_threshold): direct anonymous
 *      OS mappings tracked in a 64-bucket cookie-verified hash table.
 *
 * Hardening invariants:
 *   - 24 KiB PROT_NONE guard region at the end of Slice 0 (40960..65535)
 *     separating segment metadata/bitmaps from Slice 1 user payloads.
 *   - Out-of-band allocation (owner_bmap) and remote-free (xfree_bmap) bitmaps
 *     in Slice 0; unaligned or interior pointers trap via multiplicative
 *     inverse (inv64_odd) index validation.
 *   - 17-bit segment-relative XOR-rotated freelist words at slot offset 0 plus
 *     an odd address-salted canary tag at slot offset +8, paired with a
 *     SEQ_CST Dekker barrier to trap local, delayed, and cross-thread
 *     double-frees deterministically.
 *
 * Lock hierarchy (strict DAG; never invert):
 *   Rank 0: stdio stream lock (flockfile) -- strictly outside Ranks 1..4
 *   Rank 1: __minano_heaps_lock           -- active/free thread heap lists
 *   Rank 2: h->slice_lock                 -- per-heap segments & slice tables
 *   Rank 3: __minano_seg_lock             -- global segment lists & radix map
 *   Rank 4: __minano_huge_lock            -- huge hash table, stats & tunings
 */

#include <stddef.h>
#include <stdint.h>
#include <limits.h>
#include <errno.h>
#include <string.h>
#include <sys/mman.h>

#ifdef hidden
#define MI_HIDDEN hidden
#else
#define MI_HIDDEN __attribute__((__visibility__("hidden")))
#endif

#define MI_LIKELY(x)   __builtin_expect(!!(x), 1)
#define MI_UNLIKELY(x) __builtin_expect(!!(x), 0)

#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#endif

#ifndef MADV_NOHUGEPAGE
#define MADV_NOHUGEPAGE 15
#endif

/* Fundamental alignment, OS page, segment (2 MiB), and slice (64 KiB) geometry */
#define MI_OS_PAGE_SHIFT           12U
#define MI_OS_PAGE_SIZE            (1UL << MI_OS_PAGE_SHIFT)    /* 4 KiB */
#define MI_OS_PAGE_MASK            (~(MI_OS_PAGE_SIZE - 1UL))
#define MI_MAX_ALLOC_SIZE          (SIZE_MAX / 2 - MI_OS_PAGE_SIZE)

#define MI_ALIGN_SHIFT             4U
#define MI_ALIGN_UNIT              (1UL << MI_ALIGN_SHIFT)      /* 16 B */
#define MI_ALIGN_MASK              (MI_ALIGN_UNIT - 1UL)
#define MI_SLOT_TAG_OFFSET         8UL

#define MI_SEG_SHIFT               21
#define MI_SEG_SIZE                (1UL << MI_SEG_SHIFT)        /* 2 MiB */
#define MI_SEG_MASK                (~(MI_SEG_SIZE - 1UL))
#define MI_SEG_OFFSET_MASK         (MI_SEG_SIZE - 1UL)

#define MI_SLICE_SHIFT             16
#define MI_SLICE_SIZE              (1UL << MI_SLICE_SHIFT)      /* 64 KiB */
#define MI_SLICES_PER_SEG          32U
/* Slice 0 holds metadata & guard pages; slices 1..31 start free */
#define MI_SEG_INITIAL_FREE_SLICES 0xFFFFFFFEU

/*
 * Slice 0 layout (64 KiB total):
 *   0     .. 255   : mi_segment_t header (256 B)
 *   256   .. 6399  : mi_page_t pages[32] (32 * 192 B = 6144 B)
 *   6400  .. 8191  : reserved padding up to 8 KiB
 *   8192  .. 24575 : mi_bmap_t owner_bmap[32][512 B] (16 KiB)
 *   24576 .. 40959 : mi_bmap_t xfree_bmap[32][512 B] (16 KiB)
 *   40960 .. 65535 : PROT_NONE hardware guard region (24 KiB = 6 OS pages)
 */
#define MI_SLICE_MAX_SLOTS         (MI_SLICE_SIZE / MI_ALIGN_UNIT) /* 4096 */
#define MI_SLICE_BMAP_BYTES        (MI_SLICE_MAX_SLOTS / 8UL)      /* 512 B */
#define MI_SEG_BMAP_OFF            8192UL
#define MI_SEG_XBMAP_OFF           24576UL
#define MI_SEG_GUARD_OFF           40960UL
#define MI_SEG_GUARD_LEN           (MI_SLICE_SIZE - MI_SEG_GUARD_OFF)

/* Size-class bins, TLS magazines, and cached span limits */
#define MI_BIN_COUNT               80
#define MI_BIN_LARGE_SPAN          254U
#define MI_MAG_BINS                64   /* bins 0..63: 16 B .. 16 KiB */
#define MI_MAG_SLOTS               64
#define MI_SMALL_DIRECT_MAX        1024UL
#define MI_SMALL_DIRECT_LEN        65
#define MI_MED_DIRECT_MAX          16384UL
#define MI_MAX_BIN_OBJ_SIZE        65536UL
#define MI_MAX_SPAN_SLICES         31U
#define MI_MAX_SPAN_OBJ_SIZE       ((size_t)MI_MAX_SPAN_SLICES << MI_SLICE_SHIFT) /* 1984 KiB */

/* Warm empty-segment caching & reclamation thresholds */
#define MI_HEAP_WARM_EMPTY_SEGS    2U
#define MI_GLOBAL_WARM_SEGS        2U
#define MI_GLOBAL_WARM_BUDGET      16U
#define MI_GLOBAL_MAX_FREE_SEGS    16U
#define MI_SINGLE_THR_FREE_SEGS    2U
#define MI_ABANDONED_SEG_OPS_MAX   32U
#define MI_ABANDONED_GLOB_OPS_MAX  64U
#define MI_TRIM_BATCH_SIZE         16U

/* Page cross-thread retirement states (mi_page_t::xfree_state) */
#define MI_XFREE_NORMAL            0U   /* linked in owner's bin list or being drained */
#define MI_XFREE_FULL              1U   /* retired (100% full); remote free must enqueue */
#define MI_XFREE_QUEUED            2U   /* queued on owner's delayed_xfree MPSC stack */

/* Segment & page ownership sentinels (valid mi_heap_t pointers are >= 4 KiB) */
#define MI_OWNER_FREE              ((uintptr_t)0)
#define MI_OWNER_ABANDONED         ((uintptr_t)1)
#define MI_FAST_SEG_NONE           UINTPTR_MAX

/* Freelist 64-bit word encoding geometry: [32:16] = 17-bit 16B offset, [15:0] = slot idx */
#define MI_SLOT_IDX_BITS           16U
#define MI_SLOT_OFFSET_BITS        17U
#define MI_SLOT_ROT_BITS           17U
#define MI_FREE_TAG_ROT_BITS       19U
#define MI_SLOT_BAD_NEXT           UINTPTR_MAX

#define MI_SPLITMIX_GAMMA          UINT64_C(0x9e3779b97f4a7c15)

/*
 * Pointer-width-dependent bitmap words & segment VA lookup map:
 *   - LP64: 2-level radix bitmap covering 56-bit user VA ([0, 64 PiB)).
 *       bits [55:38] : 18-bit L1 index (262,144 entries = 2 MiB MAP_NORESERVE)
 *       bits [37:21] : 17-bit L2 segment bit (131,072 segs = 16 KiB leaf)
 *       bits [20:0]  : 21-bit byte offset within 2 MiB segment
 *   - ILP32: flat 256-byte (4 KiB mmap) bitmap covering full 32-bit 4 GiB VA;
 *     4 x 32-bit xfree_bmap words share each 1-bit xfree_summary group so all
 *     4096 slice slots fit in a single 32-bit summary word without 64-bit atomics.
 */
#if UINTPTR_MAX > UINT32_MAX
#define MI_PTR_64                  1
#define MI_BMAP_BITS               64U
#define MI_BMAP_SHIFT              6U
#define MI_BMAP_MASK               63U
#define MI_SUM_GROUP_SHIFT         0U
#define MI_SUM_GROUP_WORDS         1U
#define MI_SEG_VA_BITS             56U
#define MI_SEG_L2_BITS             17U
#define MI_SEG_L1_SHIFT            (MI_SEG_SHIFT + MI_SEG_L2_BITS) /* 38 */
#define MI_SEG_L1_LEN              (1UL << (MI_SEG_VA_BITS - MI_SEG_L1_SHIFT))
#define MI_SEG_L1_BYTES            (MI_SEG_L1_LEN * sizeof(uintptr_t *))
#define MI_SEG_L2_SEGS             (1UL << MI_SEG_L2_BITS)
#define MI_SEG_L2_MASK             (MI_SEG_L2_SEGS - 1UL)
#define MI_SEG_L2_WORDS            (MI_SEG_L2_SEGS / MI_BMAP_BITS)
#define MI_SEG_L2_BYTES            (MI_SEG_L2_WORDS * sizeof(uintptr_t))
#define MI_SEG_BMAP_BYTES          MI_SEG_L1_BYTES
#define mi_ctz_bmap(x)             ((unsigned)__builtin_ctzll(x))
#define mi_popcnt_bmap(x)          ((uint32_t)__builtin_popcountll(x))
#else
#define MI_PTR_64                  0
#define MI_BMAP_BITS               32U
#define MI_BMAP_SHIFT              5U
#define MI_BMAP_MASK               31U
#define MI_SUM_GROUP_SHIFT         2U
#define MI_SUM_GROUP_WORDS         4U
#define MI_SEG_BMAP_BYTES          MI_OS_PAGE_SIZE
#define mi_ctz_bmap(x)             ((unsigned)__builtin_ctz(x))
#define mi_popcnt_bmap(x)          ((uint32_t)__builtin_popcount(x))
#endif

typedef uintptr_t mi_bmap_t;
#if MI_PTR_64
typedef mi_bmap_t *mi_seg_bmap_root_t;
#else
typedef mi_bmap_t mi_seg_bmap_root_t;
#endif
#define MI_BMAP_ONE                ((mi_bmap_t)1)
#define MI_SLICE_BMAP_WORDS        (MI_SLICE_MAX_SLOTS / MI_BMAP_BITS)

/* Modular multiplicative inverses mod 2^64 for odd size-class factors 1..15 */
#define MI_INV64_1                 UINT64_C(0x0000000000000001)
#define MI_INV64_3                 UINT64_C(0xaaaaaaaaaaaaaaab)
#define MI_INV64_5                 UINT64_C(0xcccccccccccccccd)
#define MI_INV64_7                 UINT64_C(0x6db6db6db6db6db7)
#define MI_INV64_9                 UINT64_C(0x8e38e38e38e38e39)
#define MI_INV64_11                UINT64_C(0x2e8ba2e8ba2e8ba3)
#define MI_INV64_13                UINT64_C(0x4ec4ec4ec4ec4ec5)
#define MI_INV64_15                UINT64_C(0xeeeeeeeeeeeeeeef)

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

/*
 * Per-slice page descriptor (192 B = three isolated 64 B cache lines).
 * Separating owner-mutated freelist fields (Line 0), read-mostly geometry
 * (Line 1), and cross-thread remote-free atomics (Line 2) prevents false
 * sharing between local fast-path allocation and remote frees.
 */
typedef struct mi_page {
	/* Cache Line 0: owner-private RW freelist & bump state */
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

	/* Cache Line 1: page geometry & out-of-band bitmap pointers */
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

	/* Cache Line 2: wait-free remote-free summary, lifetime pin & MPSC link */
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
	uint8_t is_warm_empty;
	uint8_t avail_bin;
	mi_page_t pages[MI_SLICES_PER_SEG] __attribute__((__aligned__(256)));
} __attribute__((__aligned__(256))) mi_segment_t;

typedef char mi_chk_seg_pages[offsetof(mi_segment_t, pages) == 256 ? 1 : -1];
typedef char mi_chk_seg_end[sizeof(mi_segment_t) <= MI_SEG_BMAP_OFF ? 1 : -1];
typedef char mi_chk_bmap_sz[MI_SLICE_BMAP_WORDS * sizeof(mi_bmap_t) == MI_SLICE_BMAP_BYTES ? 1 : -1];
typedef char mi_chk_xbmap_off[MI_SEG_BMAP_OFF + MI_SLICES_PER_SEG * MI_SLICE_BMAP_BYTES == MI_SEG_XBMAP_OFF ? 1 : -1];
typedef char mi_chk_guard_off[MI_SEG_XBMAP_OFF + MI_SLICES_PER_SEG * MI_SLICE_BMAP_BYTES == MI_SEG_GUARD_OFF ? 1 : -1];

typedef struct {
	uint16_t top;
	uint16_t cap;
} mi_mag_hdr_t;

typedef struct mi_heap {
	/* Cache Line 0: TLS fast-path keys, 1-entry segment TLB, and bins 0..7 headers */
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

extern MI_HIDDEN mi_seg_bmap_root_t *__minano_seg_bmap;

static inline size_t mi_align_up(size_t n, size_t align)
{
	return (n + align - 1UL) & ~(align - 1UL);
}

static inline int mi_is_aligned(uintptr_t v, size_t align)
{
	return (v & (align - 1UL)) == 0;
}

static inline uint64_t mi_splitmix64(uint64_t *state)
{
	uint64_t z = (*state += MI_SPLITMIX_GAMMA);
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

/* Lock-free membership query in the global 2 MiB segment VA radix bitmap */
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

/*
 * Every free slot (>= 16 B) stores:
 *   bytes [0..7]               : 64-bit XOR-rotated freelist link + slot index
 *   bytes [8..8+sizeof(ptr)-1] : odd address-salted canary tag (cleared to 0 on alloc)
 */
static inline uintptr_t *mi_slot_tag_ptr(void *p)
{
	return (uintptr_t *)((unsigned char *)p + MI_SLOT_TAG_OFFSET);
}

static inline const uintptr_t *mi_slot_tag_cptr(const void *p)
{
	return (const uintptr_t *)((const unsigned char *)p + MI_SLOT_TAG_OFFSET);
}

static inline uintptr_t mi_free_tag(uintptr_t ptr, uint64_t secret)
{
	uint64_t t = mi_rotl64((uint64_t)ptr, MI_FREE_TAG_ROT_BITS) ^ secret;
#if MI_PTR_64
	return (uintptr_t)(t | UINT64_C(1));
#else
	return ((uintptr_t)(t ^ (t >> 32))) | (uintptr_t)1U;
#endif
}

/*
 * Packs both the 16-bit slot index and the 17-bit segment-relative 16B offset
 * of `next` into a single 64-bit word, leaving the upper 31 bits zero before
 * rotation/XOR so any UAF overwrite fails bounds validation with probability ~1.
 */
static inline uint64_t mi_enc_slot(uintptr_t next, uint32_t idx, const void *slot, uint64_t key)
{
	uintptr_t seg_base = (uintptr_t)slot & MI_SEG_MASK;
	uint32_t next_q = next ? (uint32_t)((next - seg_base) >> MI_ALIGN_SHIFT) : 0U;
	uint64_t raw = ((uint64_t)next_q << MI_SLOT_IDX_BITS) | (uint64_t)(uint16_t)idx;
	return mi_rotl64(raw, MI_SLOT_ROT_BITS) ^ key ^ ((uintptr_t)slot >> MI_ALIGN_SHIFT);
}

static inline uint64_t mi_dec_slot_raw(uint64_t enc, const void *slot, uint64_t key)
{
	return mi_rotr64(enc ^ key ^ ((uintptr_t)slot >> MI_ALIGN_SHIFT), MI_SLOT_ROT_BITS);
}

static inline uintptr_t mi_dec_slot_next(uint64_t raw, const void *slot)
{
	uint64_t next_q = raw >> MI_SLOT_IDX_BITS;
	if (MI_UNLIKELY((next_q >> MI_SLOT_OFFSET_BITS) != 0))
		return MI_SLOT_BAD_NEXT;
	return next_q ? (((uintptr_t)slot & MI_SEG_MASK) + ((uintptr_t)next_q << MI_ALIGN_SHIFT)) : 0;
}

static inline mi_bmap_t *mi_seg_owner_bmap(mi_segment_t *seg, size_t slice_idx)
{
	return (mi_bmap_t *)((unsigned char *)seg + MI_SEG_BMAP_OFF + slice_idx * MI_SLICE_BMAP_BYTES);
}

static inline mi_bmap_t *mi_seg_xfree_bmap(mi_segment_t *seg, size_t slice_idx)
{
	return (mi_bmap_t *)((unsigned char *)seg + MI_SEG_XBMAP_OFF + slice_idx * MI_SLICE_BMAP_BYTES);
}

static inline uint32_t mi_slice_range_mask(unsigned s, unsigned k)
{
	return (uint32_t)(((UINT64_C(1) << k) - 1ULL) << s);
}

/* Maps n > 256 to its 8-step logarithmic size-class bin (bins 16..79) */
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
		return (int)((s - 1) >> MI_ALIGN_SHIFT);
	}
	return mi_size_to_bin_gt256(n);
}

#endif
