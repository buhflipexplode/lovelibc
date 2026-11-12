#include <malloc.h>
#include <stdio.h>
#include "meta.h"

void malloc_stats(void)
{
	struct mallinfo2 mi = mallinfo2();
	size_t mmap_cnt = 0, mmap_bytes = 0, sys_max = 0;

	rdlock();
	ensure_tunings_init();
	mmap_cnt = ctx.mmap_max_cnt;
	mmap_bytes = ctx.mmap_max_bytes;
	size_t total_sys = mi.arena + mi.hblkhd;
	if (total_sys > ctx.total_system_max)
		ctx.total_system_max = total_sys;
	sys_max = ctx.total_system_max;
	unlock();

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
