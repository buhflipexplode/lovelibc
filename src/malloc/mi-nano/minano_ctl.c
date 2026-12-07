#define _BSD_SOURCE
#include <malloc.h>
#include <errno.h>
#include <sys/mman.h>
#include "minano_internal.h"

#define MI_MAX_MXFAST 160UL

int malloc_trim(size_t pad)
{
	int saved_errno = errno;
	if (!__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE)) {
		errno = saved_errno;
		return 0;
	}

	size_t trimmed_bytes = 0;

	/*
	 * Flush the caller's own TLS magazines first so any slots belonging to
	 * abandoned segments are published before sweeping `__minano_abandoned_segs`.
	 */
	mi_heap_t *h = mi_tls_heap();
	if (h)
		__minano_trim_heap_pages(h, &trimmed_bytes);

	__minano_reclaim_abandoned(0, 1, &trimmed_bytes);
	__minano_trim_other_heaps(h, &trimmed_bytes);
	__minano_trim_free_heaps(&trimmed_bytes);

	for (;;) {
		mi_segment_t *batch[MI_TRIM_BATCH_SIZE];
		size_t nbatch = 0;

		mi_seg_lock();
		while (__minano_free_segs && nbatch < MI_TRIM_BATCH_SIZE &&
		       __minano_free_seg_cnt * MI_SEG_SIZE > pad) {
			mi_segment_t *seg = __minano_free_segs;
			mi_seg_check_cookie(seg);
			__minano_free_segs = seg->next;
			__minano_free_seg_cnt--;
			if (seg->dirty_slices &&
			    __atomic_load_n(&__minano_warm_seg_cnt, __ATOMIC_RELAXED) > 0)
				__atomic_sub_fetch(&__minano_warm_seg_cnt, 1, __ATOMIC_RELAXED);

			mi_seg_bmap_clear((uintptr_t)seg);
			__minano_seg_all_remove(seg);
			batch[nbatch++] = seg;
		}
		mi_seg_unlock();

		if (!nbatch)
			break;
		for (size_t i = 0; i < nbatch; i++) {
			if (__munmap(batch[i], MI_SEG_SIZE) == 0)
				trimmed_bytes += MI_SEG_SIZE;
		}
	}

	if (pad > 0) {
		mi_seg_lock();
		for (mi_segment_t *seg = __minano_free_segs; seg; seg = seg->next) {
			if (seg->dirty_slices) {
				__minano_seg_purge_slices(seg, seg->dirty_slices, &trimmed_bytes);
				seg->dirty_slices = 0;
			}
		}
		__atomic_store_n(&__minano_warm_seg_cnt, 0, __ATOMIC_RELAXED);
		mi_seg_unlock();
	}

	errno = saved_errno;
	return trimmed_bytes > 0 ? 1 : 0;
}

static void stats_accum_seg(const mi_segment_t *seg, struct mallinfo2 *mi,
                            size_t *bin_cnt, size_t *bin_bytes)
{
	size_t used_sl = seg->used_slices;
	size_t dirty_free_sl = (size_t)__builtin_popcount(seg->free_slices & seg->dirty_slices);
	mi->arena += (used_sl + dirty_free_sl) * MI_SLICE_SIZE;

	uint32_t fmask = seg->free_slices;
	for (unsigned s = 1; s < MI_SLICES_PER_SEG; ) {
		if (fmask & (1U << s)) {
			s++;
			continue;
		}
		const mi_page_t *p = &seg->pages[s];
		unsigned k = __atomic_load_n(&p->slice_cnt, __ATOMIC_RELAXED);
		if (!k)
			k = 1;
		uint32_t cap = __atomic_load_n(&p->capacity, __ATOMIC_RELAXED);
		uint32_t u = __atomic_load_n(&p->used, __ATOMIC_RELAXED);
		if (u > cap)
			u = cap;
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

/*
 * Acquires the full canonical lock hierarchy (Ranks 1 -> 2* -> 3 -> 4) to
 * snapshot active heaps, abandoned segments, cached empty segments, and huge
 * OS mappings without racing against slice transitions or fork().
 */
hidden void __minano_collect_stats(struct mallinfo2 *mi_out, size_t *bin_cnt,
                                   size_t *bin_bytes, size_t *sys_max_out)
{
	struct mallinfo2 mi = { 0 };
	size_t mag_bytes = 0;
	size_t mag_blocks = 0;

	mi_heaps_lock();
	for (mi_heap_t *h = __minano_active_heaps; h; h = h->next_heap)
		mi_slice_lock(h);
	mi_seg_lock();
	mi_huge_lock();

	for (mi_heap_t *h = __minano_active_heaps; h; h = h->next_heap) {
		for (int b = 0; b < MI_MAG_BINS; b++) {
			uint16_t top = __atomic_load_n(&h->mag_hdr[b].top, __ATOMIC_RELAXED);
			if (top > MI_MAG_SLOTS)
				top = MI_MAG_SLOTS;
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

	/* Magazine slots remain counted in page->used until flushed; subtract them */
	mi.uordblks = (mi.uordblks >= mag_bytes) ? (mi.uordblks - mag_bytes) : 0;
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

	mi_huge_unlock();
	mi_seg_unlock();
	for (mi_heap_t *h = __minano_active_heaps; h; h = h->next_heap)
		mi_slice_unlock(h);
	mi_heaps_unlock();

	if (mi_out)
		*mi_out = mi;
}

struct mallinfo2 mallinfo2(void)
{
	struct mallinfo2 mi = { 0 };
	if (!__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		return mi;

	__minano_collect_stats(&mi, 0, 0, 0);
	return mi;
}

int mallopt(int param, int val)
{
	int ok = 0;

	mi_huge_lock();
	__minano_ensure_tune();

	switch (param) {
	case M_MXFAST:
		if (val >= 0 && (size_t)val <= MI_MAX_MXFAST) {
			__minano_tune.mxfast = (size_t)val;
			ok = 1;
		}
		break;
	case M_NLBLKS:
	case M_GRAIN:
		if (val > 0)
			ok = 1;
		break;
	case M_KEEP:
		ok = 1;
		break;
	case M_TRIM_THRESHOLD:
		if (val >= -1) {
			__minano_tune.trim_threshold = (val < 0) ? (size_t)-1 : (size_t)val;
			ok = 1;
		}
		break;
	case M_TOP_PAD:
		if (val >= 0) {
			__minano_tune.top_pad = (size_t)val;
			ok = 1;
		}
		break;
	case M_MMAP_THRESHOLD:
		if (val >= 0) {
			__atomic_store_n(&__minano_tune.mmap_threshold, (size_t)val, __ATOMIC_RELAXED);
			ok = 1;
		}
		break;
	case M_MMAP_MAX:
		if (val >= 0) {
			__atomic_store_n(&__minano_tune.mmap_max, val, __ATOMIC_RELAXED);
			ok = 1;
		}
		break;
	case M_CHECK_ACTION:
		if (val >= 0) {
			__minano_tune.check_action = val;
			ok = 1;
		}
		break;
	case M_PERTURB:
		__atomic_store_n(&__minano_perturb, val ? (val & 0xff) : 0, __ATOMIC_RELAXED);
		ok = 1;
		break;
	case M_ARENA_TEST:
		if (val > 0) {
			__minano_tune.arena_test = (size_t)val;
			ok = 1;
		}
		break;
	case M_ARENA_MAX:
		if (val > 0) {
			__minano_tune.arena_max = (size_t)val;
			ok = 1;
		}
		break;
	default:
		ok = 0;
		break;
	}

	uint8_t sflags = (__minano_perturb != 0 ||
		(__minano_tune.mmap_threshold > 0 &&
		 __minano_tune.mmap_threshold <= MI_MAX_BIN_OBJ_SIZE)) ? 1u : 0u;
	__atomic_store_n(&__minano_slow_flags, sflags, __ATOMIC_RELAXED);

	mi_huge_unlock();
	return ok;
}
