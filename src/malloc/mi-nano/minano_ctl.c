#define _BSD_SOURCE
#include <malloc.h>
#include <errno.h>
#include <sys/mman.h>
#include "minano.h"

#define seg_lock   mi_seg_lock
#define seg_unlock mi_seg_unlock
#define huge_lock   mi_huge_lock
#define huge_unlock mi_huge_unlock

int malloc_trim(size_t pad)
{
	int saved_errno = errno;
	if (!__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE)) {
		errno = saved_errno;
		return 0;
	}

	size_t trimmed_bytes = 0;

	/* Trim calling thread's own segments/magazines/batches first so any remote
	 * slots targeting abandoned segments are published before sweeping them */
	mi_heap_t *h = mi_tls_heap();
	if (h)
		__minano_trim_heap_pages(h, &trimmed_bytes);

	/* Sweep any abandoned segments and purge dirty free slices on partial ones */
	__minano_reclaim_abandoned(0, 1, &trimmed_bytes);

	/* Purge dirty free slices on other live heaps and flag them for TLS trim */
	__minano_trim_other_heaps(h, &trimmed_bytes);

	/* Unmap cached thread heap structs from exited threads */
	__minano_trim_free_heaps(&trimmed_bytes);

	/* Unmap globally cached empty segments exceeding pad */
	for (;;) {
		mi_segment_t *batch[16];
		size_t nbatch = 0;

		seg_lock();
		while (__minano_free_segs && nbatch < 16 &&
		       __minano_free_seg_cnt * MI_SEG_SIZE > pad) {
			mi_segment_t *seg = __minano_free_segs;
			__minano_free_segs = seg->next;
			__minano_free_seg_cnt--;
			if (seg->dirty_slices && __minano_warm_seg_cnt > 0)
				__minano_warm_seg_cnt--;

			size_t idx = (uintptr_t)seg >> MI_SEG_SHIFT;
			__atomic_fetch_and(&__minano_seg_bmap[idx >> 6],
				~(UINT64_C(1) << (idx & 63)), __ATOMIC_RELEASE);

			if (seg->all_prev) seg->all_prev->all_next = seg->all_next;
			else __minano_all_segs = seg->all_next;
			if (seg->all_next) seg->all_next->all_prev = seg->all_prev;
			seg->all_prev = seg->all_next = 0;

			batch[nbatch++] = seg;
		}
		seg_unlock();

		if (!nbatch)
			break;
		for (size_t i = 0; i < nbatch; i++) {
			if (__munmap(batch[i], MI_SEG_SIZE) == 0)
				trimmed_bytes += MI_SEG_SIZE;
		}
	}

	if (pad > 0) {
		seg_lock();
		for (mi_segment_t *seg = __minano_free_segs; seg; seg = seg->next) {
			uint32_t d = seg->dirty_slices;
			while (d) {
				unsigned s = (unsigned)__builtin_ctz(d);
				if (__madvise((unsigned char *)seg + ((size_t)s << MI_SLICE_SHIFT), MI_SLICE_SIZE, MADV_DONTNEED) == 0)
					trimmed_bytes += MI_SLICE_SIZE;
				d &= d - 1u;
			}
			seg->dirty_slices = 0;
		}
		__minano_warm_seg_cnt = 0;
		seg_unlock();
	}

	errno = saved_errno;
	return trimmed_bytes > 0 ? 1 : 0;
}

struct mallinfo2 mallinfo2(void)
{
	struct mallinfo2 mi = { 0 };
	if (!__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		return mi;

	seg_lock();
	huge_lock();

	for (mi_segment_t *seg = __minano_all_segs; seg; seg = seg->all_next) {
		size_t used_sl = seg->used_slices;
		size_t dirty_free_sl = (size_t)__builtin_popcount(seg->free_slices & seg->dirty_slices);
		mi.arena += (used_sl + dirty_free_sl) * MI_SLICE_SIZE;

		uint32_t fmask = seg->free_slices;
		for (size_t s = 1; s < MI_SLICES_PER_SEG; ) {
			if (fmask & (1U << s)) {
				s++;
				continue;
			}
			const mi_page_t *p = &seg->pages[s];
			unsigned k = p->slice_cnt ? p->slice_cnt : 1;
			uint32_t cap = p->capacity;
			uint32_t u = __atomic_load_n(&p->used, __ATOMIC_RELAXED);
			if (u > cap) u = cap;
			size_t st = p->stride;
			mi.uordblks += (size_t)u * st;
			size_t nfree = cap - u;
			mi.ordblks += nfree;
			mi.fordblks += nfree * st;
			s += k;
		}
	}

	mi.hblks = __minano_huge_cur_cnt;
	mi.hblkhd = __minano_huge_cur_bytes;

	size_t cur_sys = mi.arena + mi.hblkhd;
	if (cur_sys > __minano_sys_max_bytes)
		__minano_sys_max_bytes = cur_sys;

	huge_unlock();
	seg_unlock();
	return mi;
}

int mallopt(int param, int val)
{
	int ok = 0;

	huge_lock();
	__minano_ensure_tune();

	switch (param) {
	case M_MXFAST:
		if (val >= 0 && (size_t)val <= 160) {
			__minano_tune.mxfast = (size_t)val;
			ok = 1;
		}
		break;
	case M_NLBLKS:
	case M_GRAIN:
		if (val > 0) ok = 1;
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
		(__minano_tune.mmap_threshold > 0 && __minano_tune.mmap_threshold <= MI_MAX_BIN_OBJ_SIZE)) ? 1u : 0u;
	__atomic_store_n(&__minano_slow_flags, sflags, __ATOMIC_RELAXED);

	huge_unlock();
	return ok;
}
