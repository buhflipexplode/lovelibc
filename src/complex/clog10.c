#define _GNU_SOURCE
#include "complex_impl.h"

/*
 * Base-10 complex logarithm clog10(z) = log10(|z|) + i * atan2(Im(z), Re(z)) / ln(10).
 * Near the unit circle (0.5 <= max(|x|,|y|) <= 1.5), evaluates 0.5 * log1p(|z|^2 - 1)
 * using (big - 1)*(big + 1) + small^2 in extended precision to prevent loss of
 * significance when |z| ~= 1.
 */
#define LN10_L     2.302585092994045684017991454684364208L
#define LN10_D     2.30258509299404568402
#define PI_LN10    1.36437635384184134749
#define PI2_LN10   0.68218817692092067374
#define PI4_LN10   0.34109408846046033687
#define PI34_LN10  1.02328226538138101061

double complex clog10(double complex z)
{
	double x = creal(z);
	double y = cimag(z);

	if (isinf(x) || isinf(y)) {
		double im;
		if (isinf(x)) {
			if (isnan(y))
				im = y;
			else if (isinf(y))
				im = copysign(signbit(x) ? PI34_LN10 : PI4_LN10, y);
			else
				im = signbit(x) ? copysign(PI_LN10, y) : copysign(0.0, y);
		} else {
			im = isnan(x) ? x : copysign(PI2_LN10, y);
		}
		return CMPLX((double)INFINITY, im);
	}

	if (isnan(x) || isnan(y)) {
		double nanv = isnan(x) ? x : y;
		return CMPLX(nanv, nanv);
	}

	double ax = fabs(x);
	double ay = fabs(y);
	double big = ax >= ay ? ax : ay;
	double small = ax >= ay ? ay : ax;

	if (big == 0.0) {
		double re = log10(big);
		double im = signbit(x) ? copysign(PI_LN10, y) : copysign(0.0, y);
		return CMPLX(re, im);
	}

	double re;
	if (small == 0.0) {
		re = log10(big);
	} else if (big >= 0.5 && big <= 1.5) {
#if LDBL_MANT_DIG > 53
		long double t = big < 0.85
			? (long double)big * big + (long double)small * small - 1.0L
			: ((long double)big - 1.0L) * ((long double)big + 1.0L) + (long double)small * small;
		re = (double)(0.5L * log1pl(t) / LN10_L);
#else
		double t = big < 0.85
			? fma(big, big, fma(small, small, -1.0))
			: (big - 1.0) * (big + 1.0) + small * small;
		re = 0.5 * log1p(t) / LN10_D;
#endif
	} else {
		double r = small / big;
#if LDBL_MANT_DIG > 53
		re = (double)(log10l((long double)big) + (r > 0x1p-64 ? 0.5L * log1pl((long double)r * r) / LN10_L : 0.0L));
#else
		re = log10(big) + (r > 0x1p-54 ? 0.5 * log1p(r * r) / LN10_D : 0.0);
#endif
	}

#if LDBL_MANT_DIG > 53
	double im = (double)(atan2l((long double)y, (long double)x) / LN10_L);
#else
	double im = atan2(y, x) / LN10_D;
#endif
	return CMPLX(re, im);
}

weak_alias(clog10, __clog10);
