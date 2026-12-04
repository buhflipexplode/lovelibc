#ifndef FROMFP_IMPL_H
#define FROMFP_IMPL_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fenv.h>
#include "libm.h"

static inline unsigned int fromfp_clamp_width(unsigned int width, int max_exp, int is_signed)
{
	unsigned int cap = (unsigned int)max_exp + (is_signed ? 1U : 0U);
	return width > cap ? cap : width;
}

static inline int fromfp_round_away_lt1(int round, int sign, int half, int gt_half)
{
	switch (round) {
	case FP_INT_UPWARD:
		return !sign;
	case FP_INT_DOWNWARD:
		return sign;
	case FP_INT_TONEARESTFROMZERO:
		return half || gt_half;
	case FP_INT_TONEAREST:
		return gt_half;
	case FP_INT_TOWARDZERO:
	default:
		return 0;
	}
}

static inline int fromfp_round_away_frac(int round, int sign, int gt_half, int eq_half, int lsb_odd)
{
	switch (round) {
	case FP_INT_UPWARD:
		return !sign;
	case FP_INT_DOWNWARD:
		return sign;
	case FP_INT_TONEARESTFROMZERO:
		return gt_half || eq_half;
	case FP_INT_TONEAREST:
		return gt_half || (eq_half && lsb_odd);
	case FP_INT_TOWARDZERO:
	default:
		return 0;
	}
}

static inline int fromfp_in_range(int is_signed, int sign, int exp, unsigned int w, int has_nonzero_frac)
{
	if (!is_signed) {
		if (sign)
			return 0;
		return exp < (int)w;
	}
	if (!sign)
		return exp < (int)w - 1;
	if (exp < (int)w - 1)
		return 1;
	if (exp > (int)w - 1)
		return 0;
	return !has_nonzero_frac;
}

#endif
