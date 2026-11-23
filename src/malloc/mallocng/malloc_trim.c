#define _BSD_SOURCE
#include <malloc.h>
#include <sys/mman.h>
#include <errno.h>
#include "meta.h"

struct trim_unmap {
	void *base;
	size_t len;
};

int malloc_trim(size_t pad)
{
	int saved_errno = errno;
	int trimmed = 0;
	size_t pgsz;

	for (;;) {
		struct trim_unmap batch[32];
		size_t nbatch = 0;

		wrlock();
		if (!ctx.init_done) {
			unlock();
			break;
		}
		pgsz = PGSZ;
		if (pgsz < 4096) pgsz = 4096;

		/* Estimate currently free bytes across managed groups. */
		size_t free_bytes = 0;
		for (struct meta_area *ma = ctx.meta_area_head; ma; ma = ma->next) {
			int used = ma->nslots;
			if (ma == ctx.meta_area_tail)
				used -= (int)ctx.avail_meta_count;
			for (int i = 0; i < used; i++) {
				struct meta *m = &ma->slots[i];
				if (!m->mem || m->sizeclass >= 48) continue;
				uint32_t all_mask = (uint32_t)(((uint64_t)2 << m->last_idx) - 1);
				uint32_t fmask = ((uint32_t)m->avail_mask | (uint32_t)m->freed_mask) & all_mask;
				if (!fmask) continue;
				free_bytes += (size_t)__builtin_popcount(fmask) * get_stride(m);
			}
		}

		if (free_bytes <= pad) {
			unlock();
			break;
		}
		size_t budget = free_bytes - pad;

		/* Reclaim fully-free slab groups retained in active lists. */
		for (int sc = 0; sc < 48 && nbatch < 32 && budget > 0; sc++) {
			struct meta *head = ctx.active[sc];
			if (!head) continue;
			struct meta *m = head;
			for (;;) {
				struct meta *next = m->next;
				uint32_t all_mask = (uint32_t)(((uint64_t)2 << m->last_idx) - 1);
				uint32_t fmask = ((uint32_t)m->avail_mask | (uint32_t)m->freed_mask) & all_mask;
				if (fmask == all_mask && m->freeable && m->maplen) {
					size_t mlen = (size_t)m->maplen * 4096UL;
					if (mlen <= budget || pad == 0) {
						int removed_head = (m == head);
						dequeue(&ctx.active[sc], m);
						ctx.usage_by_class[sc] -= (size_t)m->last_idx + 1;
						batch[nbatch].base = m->mem;
						batch[nbatch].len = mlen;
						nbatch++;
						free_meta(m);
						budget = budget > mlen ? budget - mlen : 0;
						if (nbatch == 32 || !ctx.active[sc] || !budget)
							break;
						if (removed_head) {
							head = m = ctx.active[sc];
							continue;
						}
					}
				}
				m = next;
				if (m == head) break;
			}
		}

		if (nbatch > 0) {
			unlock();
			for (size_t i = 0; i < nbatch; i++) {
				if (munmap(batch[i].base, batch[i].len) == 0)
					trimmed = 1;
			}
			continue;
		}

		/* Advise unused whole-page interiors inside active free slots back to the OS. */
		for (struct meta_area *ma = ctx.meta_area_head; ma && budget >= pgsz; ma = ma->next) {
			int used = ma->nslots;
			if (ma == ctx.meta_area_tail)
				used -= (int)ctx.avail_meta_count;
			for (int i = 0; i < used && budget >= pgsz; i++) {
				struct meta *m = &ma->slots[i];
				if (!m->mem || m->sizeclass >= 48) continue;
				size_t stride = get_stride(m);
				if (stride < pgsz + IB) continue;

				uint32_t all_mask = (uint32_t)(((uint64_t)2 << m->last_idx) - 1);
				uint32_t fmask = ((uint32_t)m->avail_mask | (uint32_t)m->freed_mask) & all_mask;
				if (!fmask) continue;

				uintptr_t hdr_page = (uintptr_t)m->mem & -(uintptr_t)pgsz;
				for (int idx = 0; idx <= (int)m->last_idx && budget >= pgsz; idx++) {
					if (!(fmask & (1u << idx))) continue;
					unsigned char *start = m->mem->storage + stride * (size_t)idx;
					unsigned char *end = start + stride - IB;
					uintptr_t base = ((uintptr_t)start + pgsz - 1) & -(uintptr_t)pgsz;
					if (base == hdr_page) base += pgsz;
					uintptr_t limit = (uintptr_t)end & -(uintptr_t)pgsz;
					if (limit > base) {
						size_t len = (size_t)(limit - base);
						if (len > budget && pad > 0)
							len = budget & -(uintptr_t)pgsz;
						if (len >= pgsz && madvise((void *)base, len, MADV_DONTNEED) == 0) {
							trimmed = 1;
							budget = budget > len ? budget - len : 0;
						}
					}
				}
			}
		}

		unlock();
		break;
	}

	errno = saved_errno;
	return trimmed;
}
