#include <malloc.h>
#include <stdio.h>
#include <errno.h>
#include "meta.h"

struct size_bucket {
	size_t from;
	size_t to;
	size_t total;
	size_t count;
};

int malloc_info(int options, FILE *fp)
{
	if (options != 0)
		return EINVAL;
	if (!fp)
		return EINVAL;

	struct size_bucket buckets[48];
	size_t nbuckets = 0;
	size_t fast_cnt = 0, fast_bytes = 0;
	size_t rest_cnt = 0, rest_bytes = 0;
	size_t mmap_cnt = 0, mmap_bytes = 0;
	size_t arena_bytes = 0, sys_max = 0;

	rdlock();
	ensure_tunings_init();
	if (ctx.init_done) {
		for (int sc = 0; sc < 48; sc++) {
			size_t sz = (size_t)size_classes[sc] * UNIT - IB;
			buckets[sc].from = sc == 0 ? 1 : (size_t)size_classes[sc - 1] * UNIT - IB + 1;
			buckets[sc].to = sz;
			buckets[sc].total = 0;
			buckets[sc].count = 0;
		}
		nbuckets = 48;

		for (struct meta_area *ma = ctx.meta_area_head; ma; ma = ma->next) {
			int used = ma->nslots;
			if (ma == ctx.meta_area_tail)
				used -= (int)ctx.avail_meta_count;

			for (int i = 0; i < used; i++) {
				struct meta *m = &ma->slots[i];
				if (!m->mem) continue;
				if (m->sizeclass >= 48) {
					mmap_cnt++;
					mmap_bytes += (size_t)m->maplen * 4096UL;
					continue;
				}
				size_t stride = get_stride(m);
				size_t cnt = (size_t)m->last_idx + 1;
				uint32_t all_mask = (uint32_t)(((uint64_t)2 << m->last_idx) - 1);
				uint32_t freed = (uint32_t)__atomic_load_n(&m->freed_mask, __ATOMIC_RELAXED);
				uint32_t fmask = ((uint32_t)m->avail_mask | freed) & all_mask;
				size_t nfree = (size_t)__builtin_popcount(fmask);

				if (m->maplen)
					arena_bytes += (size_t)m->maplen * 4096UL;
				else if (!m->freeable)
					arena_bytes += cnt * stride + UNIT;

				if (nfree > 0) {
					size_t bytes = nfree * stride;
					buckets[m->sizeclass].count += nfree;
					buckets[m->sizeclass].total += bytes;
					rest_cnt += nfree;
					rest_bytes += bytes;
				}
			}
		}
		size_t cur_sys = arena_bytes + mmap_bytes;
		if (cur_sys > ctx.total_system_max)
			ctx.total_system_max = cur_sys;
		sys_max = ctx.total_system_max;
	}
	unlock();

	size_t cur_sys = arena_bytes + mmap_bytes;
	flockfile(fp);
	fprintf(fp, "<malloc version=\"1\">\n");
	fprintf(fp, "<heap nr=\"0\">\n");
	fprintf(fp, "<sizes>\n");
	for (size_t i = 0; i < nbuckets; i++) {
		if (buckets[i].count == 0) continue;
		fprintf(fp, "<size from=\"%zu\" to=\"%zu\" total=\"%zu\" count=\"%zu\"/>\n",
			buckets[i].from, buckets[i].to, buckets[i].total, buckets[i].count);
	}
	fprintf(fp, "</sizes>\n");
	fprintf(fp, "<total type=\"fast\" count=\"%zu\" size=\"%zu\"/>\n", fast_cnt, fast_bytes);
	fprintf(fp, "<total type=\"rest\" count=\"%zu\" size=\"%zu\"/>\n", rest_cnt, rest_bytes);
	fprintf(fp, "<system type=\"current\" size=\"%zu\"/>\n", arena_bytes);
	fprintf(fp, "<system type=\"max\" size=\"%zu\"/>\n", sys_max);
	fprintf(fp, "<aspace type=\"total\" size=\"%zu\"/>\n", arena_bytes);
	fprintf(fp, "<aspace type=\"mprotect\" size=\"%zu\"/>\n", arena_bytes);
	fprintf(fp, "</heap>\n");
	fprintf(fp, "<total type=\"fast\" count=\"%zu\" size=\"%zu\"/>\n", fast_cnt, fast_bytes);
	fprintf(fp, "<total type=\"rest\" count=\"%zu\" size=\"%zu\"/>\n", rest_cnt, rest_bytes);
	fprintf(fp, "<total type=\"mmap\" count=\"%zu\" size=\"%zu\"/>\n", mmap_cnt, mmap_bytes);
	fprintf(fp, "<system type=\"current\" size=\"%zu\"/>\n", cur_sys);
	fprintf(fp, "<system type=\"max\" size=\"%zu\"/>\n", sys_max);
	fprintf(fp, "<aspace type=\"total\" size=\"%zu\"/>\n", cur_sys);
	fprintf(fp, "<aspace type=\"mprotect\" size=\"%zu\"/>\n", cur_sys);
	fprintf(fp, "</malloc>\n");
	int err = ferror(fp) ? EIO : 0;
	funlockfile(fp);
	return err;
}
