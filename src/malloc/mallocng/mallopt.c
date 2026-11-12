#include <malloc.h>
#include "meta.h"

int mallopt(int param, int val)
{
	int ok = 0;

	wrlock();
	ensure_tunings_init();

	switch (param) {
	case M_MXFAST:
		if (val >= 0 && (size_t)val <= 160) {
			ctx.mxfast = (size_t)val;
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
			ctx.trim_threshold = (val < 0) ? (size_t)-1 : (size_t)val;
			ok = 1;
		}
		break;
	case M_TOP_PAD:
		if (val >= 0) {
			ctx.top_pad = (size_t)val;
			ok = 1;
		}
		break;
	case M_MMAP_THRESHOLD:
		if (val >= 0) {
			__atomic_store_n(&ctx.mmap_threshold, (size_t)val, __ATOMIC_RELAXED);
			ok = 1;
		}
		break;
	case M_MMAP_MAX:
		if (val >= 0) {
			__atomic_store_n(&ctx.mmap_max, val, __ATOMIC_RELAXED);
			ok = 1;
		}
		break;
	case M_CHECK_ACTION:
		if (val >= 0) {
			ctx.check_action = val;
			ok = 1;
		}
		break;
	case M_PERTURB:
		__atomic_store_n(&ctx.perturb_byte, val ? (val & 0xff) : 0, __ATOMIC_RELAXED);
		ok = 1;
		break;
	case M_ARENA_TEST:
		if (val > 0) {
			ctx.arena_test = (size_t)val;
			ok = 1;
		}
		break;
	case M_ARENA_MAX:
		if (val > 0) {
			ctx.arena_max = (size_t)val;
			ok = 1;
		}
		break;
	default:
		ok = 0;
		break;
	}

	unlock();
	return ok;
}
