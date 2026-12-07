#include "fromfp_impl.h"
#include "f128_soft.h"

static f128_abi_t fromfp_f128_domain(void)
{
	errno = EDOM;
	feraiseexcept(FE_INVALID);
	return f128_to_abi(f128_nan(0));
}

static f128_abi_t fromfp_f128_core(f128_abi_t x, int round, unsigned int width,
	int is_signed, int raise_inexact)
{
	f128_u a = f128_from_abi(x);
	int sign = f128_sign(a);
	int inexact = 0, re, mant_nonzero;
	unsigned int w;

	if (!f128_is_finite(a) || width == 0)
		return fromfp_f128_domain();
	if (f128_is_zero(a))
		return x;

	w = fromfp_clamp_width(width, F128_EXP_BIAS + 1, is_signed);
	a = __f128_round_int(a, round, &inexact);

	if (f128_is_zero(a)) {
		if (raise_inexact && inexact)
			feraiseexcept(FE_INEXACT);
		return f128_to_abi(a);
	}

	re = f128_exp(a) - F128_EXP_BIAS;
	mant_nonzero = ((a.hi & F128_FRAC_HI) | a.lo) != 0;
	if (!fromfp_in_range(is_signed, sign, re, w, mant_nonzero))
		return fromfp_f128_domain();

	if (raise_inexact && inexact)
		feraiseexcept(FE_INEXACT);
	return f128_to_abi(a);
}

f128_abi_t fromfpf128(f128_abi_t x, int round, unsigned int width) { return fromfp_f128_core(x, round, width, 1, 0); }
f128_abi_t ufromfpf128(f128_abi_t x, int round, unsigned int width) { return fromfp_f128_core(x, round, width, 0, 0); }
f128_abi_t fromfpxf128(f128_abi_t x, int round, unsigned int width) { return fromfp_f128_core(x, round, width, 1, 1); }
f128_abi_t ufromfpxf128(f128_abi_t x, int round, unsigned int width) { return fromfp_f128_core(x, round, width, 0, 1); }
