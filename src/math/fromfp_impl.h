#ifndef FROMFP_IMPL_H
#define FROMFP_IMPL_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fenv.h>
#include "libm.h"

/*
 * Shared helpers for C23 7.12.9.9 integer-width rounding functions:
 *   fromfp / ufromfp / fromfpx / ufromfpx
 *
 * Rules:
 *   1. If x is NaN, infinite, or width == 0, a domain error occurs (EDOM +
 *      FE_INVALID, returning quiet NaN; FE_INEXACT is NOT raised).
 *   2. Finite x is rounded to an integral value using the explicit FP_INT_*
 *      direction argument (independent of the dynamic rounding mode).
 *   3. Signed range is two's-complement [-2^(w-1), 2^(w-1) - 1]; unsigned
 *      range is [0, 2^w - 1]. Values rounding to +-0 are in range for all
 *      w >= 1 and preserve the sign bit of x. Out-of-range rounded values
 *      trigger a domain error without raising FE_INEXACT.
 *   4. Only the *x variants (fromfpx / ufromfpx) raise FE_INEXACT when a
 *      valid result differs from x.
 */

static inline unsigned int fromfp_clamp_width(unsigned int width, int max_exp, int is_signed)
{
	unsigned int cap = (unsigned int)max_exp + (is_signed ? 1U : 0U);
	return width > cap ? cap : width;
}

static inline int fromfp_round_away(int round, int sign, int gt_half, int eq_half, int lsb_odd)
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

/*
 * Check whether non-zero rounded integer (-1)^sign * 2^exp * (1 + mant) fits
 * in width w:
 *   - Unsigned [0, 2^w - 1]        : requires sign == 0 and exp <= w - 1.
 *   - Signed [-2^(w-1), 2^(w-1)-1] : positive requires exp < w - 1; negative
 *     allows exp < w - 1 or exact -2^(w-1) (exp == w - 1 && !mant_nonzero).
 */
static inline int fromfp_in_range(int is_signed, int sign, int exp,
	unsigned int w, int mant_nonzero)
{
	if (!is_signed)
		return !sign && exp < (int)w;
	if (!sign)
		return exp < (int)w - 1;
	if (exp != (int)w - 1)
		return exp < (int)w - 1;
	return !mant_nonzero;
}

#endif
