#include <malloc.h>
#include <stdio.h>
#include <errno.h>
#include "minano_internal.h"

/*
 * Both malloc_stats() and malloc_info() snapshot all allocator state and
 * release every allocator lock (Ranks 1..4) BEFORE acquiring the target FILE
 * lock (Rank 0), preventing lock-order inversion if stdio allocates a buffer.
 */
void malloc_stats(void)
{
	struct mallinfo2 mi = mallinfo2();
	size_t mmap_cnt = 0, mmap_bytes = 0, sys_max = 0;

	mi_huge_lock();
	__minano_ensure_tune();
	mmap_cnt = __minano_huge_max_cnt;
	mmap_bytes = __minano_huge_max_bytes;
	size_t total_sys = mi.arena + mi.hblkhd;
	if (total_sys > __minano_sys_max_bytes)
		__minano_sys_max_bytes = total_sys;
	sys_max = __minano_sys_max_bytes;
	mi_huge_unlock();

	size_t total_use = mi.uordblks + mi.hblkhd;
	flockfile(stderr);
	fprintf(stderr, "Arena 0:\n");
	fprintf(stderr, "system bytes     = %10zu\n", mi.arena);
	fprintf(stderr, "in use bytes     = %10zu\n", mi.uordblks);
	fprintf(stderr, "Total (incl. mmap):\n");
	fprintf(stderr, "system bytes     = %10zu\n", total_sys);
	fprintf(stderr, "in use bytes     = %10zu\n", total_use);
	fprintf(stderr, "max system bytes = %10zu\n", sys_max);
	fprintf(stderr, "max mmap regions = %10zu\n", mmap_cnt);
	fprintf(stderr, "max mmap bytes   = %10zu\n", mmap_bytes);
	funlockfile(stderr);
}

struct mi_size_bucket {
	size_t from;
	size_t to;
	size_t total;
	size_t count;
};

int malloc_info(int options, FILE *fp)
{
	if (options != 0 || !fp)
		return EINVAL;

	struct mi_size_bucket buckets[MI_BIN_COUNT];
	size_t bin_cnt[MI_BIN_COUNT] = { 0 };
	size_t bin_bytes[MI_BIN_COUNT] = { 0 };
	struct mallinfo2 mi = { 0 };
	size_t rest_cnt = 0, rest_bytes = 0;
	size_t mmap_cnt = 0, mmap_bytes = 0;
	size_t arena_bytes = 0, sys_max = 0;

	for (int b = 0; b < MI_BIN_COUNT; b++) {
		buckets[b].from = b == 0 ? 1 : (size_t)__minano_bin_strides[b - 1] + 1;
		buckets[b].to = __minano_bin_strides[b];
		buckets[b].total = 0;
		buckets[b].count = 0;
	}

	if (__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE)) {
		__minano_collect_stats(&mi, bin_cnt, bin_bytes, &sys_max);
		arena_bytes = mi.arena;
		mmap_cnt = mi.hblks;
		mmap_bytes = mi.hblkhd;
		for (int b = 0; b < MI_BIN_COUNT; b++) {
			buckets[b].count = bin_cnt[b];
			buckets[b].total = bin_bytes[b];
			rest_cnt += bin_cnt[b];
			rest_bytes += bin_bytes[b];
		}
	}

	size_t cur_sys = arena_bytes + mmap_bytes;
	flockfile(fp);
	fprintf(fp, "<malloc version=\"1\">\n");
	fprintf(fp, "<heap nr=\"0\">\n");
	fprintf(fp, "<sizes>\n");
	for (int b = 0; b < MI_BIN_COUNT; b++) {
		if (!buckets[b].count)
			continue;
		fprintf(fp, "<size from=\"%zu\" to=\"%zu\" total=\"%zu\" count=\"%zu\"/>\n",
			buckets[b].from, buckets[b].to, buckets[b].total, buckets[b].count);
	}
	fprintf(fp, "</sizes>\n");
	fprintf(fp, "<total type=\"fast\" count=\"0\" size=\"0\"/>\n");
	fprintf(fp, "<total type=\"rest\" count=\"%zu\" size=\"%zu\"/>\n", rest_cnt, rest_bytes);
	fprintf(fp, "<system type=\"current\" size=\"%zu\"/>\n", arena_bytes);
	fprintf(fp, "<system type=\"max\" size=\"%zu\"/>\n", sys_max);
	fprintf(fp, "<aspace type=\"total\" size=\"%zu\"/>\n", arena_bytes);
	fprintf(fp, "<aspace type=\"mprotect\" size=\"%zu\"/>\n", arena_bytes);
	fprintf(fp, "</heap>\n");
	fprintf(fp, "<total type=\"fast\" count=\"0\" size=\"0\"/>\n");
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
