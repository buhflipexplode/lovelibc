#include <malloc.h>
#include "meta.h"

struct mallinfo2 mallinfo2(void)
{
	struct mallinfo2 mi = {0};

	rdlock();
	if (!ctx.init_done) {
		unlock();
		return mi;
	}

	for (struct meta_area *ma = ctx.meta_area_head; ma; ma = ma->next) {
		int used = ma->nslots;
		if (ma == ctx.meta_area_tail)
			used -= (int)ctx.avail_meta_count;

		for (int i = 0; i < used; i++) {
			struct meta *m = &ma->slots[i];
			if (!m->mem)
				continue;

			if (m->sizeclass >= 48) {
				mi.hblks++;
				mi.hblkhd += (size_t)m->maplen * 4096UL;
				continue;
			}

			size_t stride = get_stride(m);
			size_t cnt = (size_t)m->last_idx + 1;
			uint32_t all_mask = (uint32_t)(((uint64_t)2 << m->last_idx) - 1);
			uint32_t freed = (uint32_t)__atomic_load_n(&m->freed_mask, __ATOMIC_RELAXED);
			uint32_t free_mask = ((uint32_t)m->avail_mask | freed) & all_mask;
			size_t nfree = (size_t)__builtin_popcount(free_mask);

			if (m->maplen) {
				mi.arena += (size_t)m->maplen * 4096UL;
			} else if (!m->freeable) {
				mi.arena += cnt * stride + UNIT;
			}

			mi.ordblks += nfree;
			mi.fordblks += nfree * stride;
		}
	}

	mi.uordblks = mi.arena >= mi.fordblks ? mi.arena - mi.fordblks : 0;
	unlock();
	return mi;
}
