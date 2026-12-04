#include "fromfp_impl.h"
#include "f128_soft.h"

static f128_abi_t fromfp_f128_domain(void)
{
	errno = EDOM;
	feraiseexcept(FE_INVALID);
	return f128_to_abi(F128_C(F128_NAN_HI, 0));
}

static f128_abi_t fromfp_f128_core(f128_abi_t x, int round, unsigned int width, int is_signed, int raise_inexact)
{
	f128_u a = f128_from_abi(x);
	int sign = f128_sign(a);
	uint64_t sign_hi = a.hi & F128_SIGN_BIT;
	int bexp = f128_exp(a);
	unsigned int w;
	int inexact = 0;
	int re, has_frac;

	if (bexp == 0x7fff || width == 0)
		return fromfp_f128_domain();

	if (((a.hi & ~F128_SIGN_BIT) | a.lo) == 0)
		return x;

	w = fromfp_clamp_width(width, 16384, is_signed);

	if (bexp < F128_EXP_BIAS) {
		uint64_t frac_hi = a.hi & F128_FRAC_HI;
		int half = (bexp == F128_EXP_BIAS - 1 && frac_hi == 0 && a.lo == 0);
		int gt_half = (bexp == F128_EXP_BIAS - 1 && (frac_hi | a.lo) != 0);
		inexact = 1;
		if (!fromfp_round_away_lt1(round, sign, half, gt_half)) {
			if (raise_inexact)
				feraiseexcept(FE_INEXACT);
			return f128_to_abi(f128_zero(sign));
		}
		a = f128_one(sign);
		re = 0;
		has_frac = 0;
	} else if (bexp < F128_EXP_BIAS + 112) {
		int f = 112 - (bexp - F128_EXP_BIAS);
		if (f == 64) {
			if (a.lo != 0) {
				uint64_t half = 1ULL << 63;
				int gt_half = a.lo > half;
				int eq_half = a.lo == half;
				int lsb_odd = (a.hi & 1ULL) != 0;
				inexact = 1;
				if (fromfp_round_away_frac(round, sign, gt_half, eq_half, lsb_odd))
					a.hi += 1ULL;
				a.lo = 0;
			}
		} else if (f < 64) {
			uint64_t mask = (1ULL << f) - 1ULL;
			uint64_t frac = a.lo & mask;
			if (frac != 0) {
				uint64_t half = 1ULL << (f - 1);
				int gt_half = frac > half;
				int eq_half = frac == half;
				int lsb_odd = (a.lo & (1ULL << f)) != 0;
				inexact = 1;
				a.lo &= ~mask;
				if (fromfp_round_away_frac(round, sign, gt_half, eq_half, lsb_odd)) {
					uint64_t nlo = a.lo + (1ULL << f);
					if (nlo < a.lo)
						a.hi += 1ULL;
					a.lo = nlo;
				}
			}
		} else {
			int fh = f - 64;
			uint64_t mask_hi = (1ULL << fh) - 1ULL;
			uint64_t frac_hi = a.hi & mask_hi;
			if (frac_hi != 0 || a.lo != 0) {
				uint64_t half_hi = 1ULL << (fh - 1);
				int gt_half = (frac_hi > half_hi) || (frac_hi == half_hi && a.lo != 0);
				int eq_half = (frac_hi == half_hi && a.lo == 0);
				int lsb_odd = (a.hi & (1ULL << fh)) != 0;
				inexact = 1;
				a.hi &= ~mask_hi;
				a.lo = 0;
				if (fromfp_round_away_frac(round, sign, gt_half, eq_half, lsb_odd))
					a.hi += 1ULL << fh;
			}
		}
		a.hi = (a.hi & ~F128_SIGN_BIT) | sign_hi;
		re = f128_exp(a) - F128_EXP_BIAS;
		has_frac = ((a.hi & F128_FRAC_HI) | a.lo) != 0;
	} else {
		re = bexp - F128_EXP_BIAS;
		has_frac = ((a.hi & F128_FRAC_HI) | a.lo) != 0;
	}

	if (!fromfp_in_range(is_signed, sign, re, w, has_frac))
		return fromfp_f128_domain();

	if (raise_inexact && inexact)
		feraiseexcept(FE_INEXACT);
	return f128_to_abi(a);
}

f128_abi_t fromfpf128(f128_abi_t x, int round, unsigned int width)
{
	return fromfp_f128_core(x, round, width, 1, 0);
}

f128_abi_t ufromfpf128(f128_abi_t x, int round, unsigned int width)
{
	return fromfp_f128_core(x, round, width, 0, 0);
}

f128_abi_t fromfpxf128(f128_abi_t x, int round, unsigned int width)
{
	return fromfp_f128_core(x, round, width, 1, 1);
}

f128_abi_t ufromfpxf128(f128_abi_t x, int round, unsigned int width)
{
	return fromfp_f128_core(x, round, width, 0, 1);
}
