#define _GNU_SOURCE
#include "complex_impl.h"

#define LN10_D      2.30258509299404568402
#define PI_LN10_F   1.36437635384184134749f
#define PI2_LN10_F  0.68218817692092067374f
#define PI4_LN10_F  0.34109408846046033687f
#define PI34_LN10_F 1.02328226538138101061f

float complex clog10f(float complex z)
{
	float x = crealf(z);
	float y = cimagf(z);

	if (isinf(x) || isinf(y)) {
		float im;
		if (isinf(x)) {
			if (isnan(y))
				im = y;
			else if (isinf(y))
				im = copysignf(signbit(x) ? PI34_LN10_F : PI4_LN10_F, y);
			else
				im = signbit(x) ? copysignf(PI_LN10_F, y) : copysignf(0.0f, y);
		} else {
			im = isnan(x) ? x : copysignf(PI2_LN10_F, y);
		}
		return CMPLXF(INFINITY, im);
	}

	if (isnan(x) || isnan(y)) {
		float nanv = isnan(x) ? x : y;
		return CMPLXF(nanv, nanv);
	}

	float ax = fabsf(x);
	float ay = fabsf(y);
	float big = ax >= ay ? ax : ay;
	float small = ax >= ay ? ay : ax;

	if (big == 0.0f) {
		float re = log10f(big);
		float im = signbit(x) ? copysignf(PI_LN10_F, y) : copysignf(0.0f, y);
		return CMPLXF(re, im);
	}

	float re;
	if (small == 0.0f) {
		re = log10f(big);
	} else if (big >= 0.5f && big <= 1.5f) {
		double t = big < 0.85f
			? (double)big * big + (double)small * small - 1.0
			: ((double)big - 1.0) * ((double)big + 1.0) + (double)small * small;
		re = (float)(0.5 * log1p(t) / LN10_D);
	} else {
		double r = (double)small / (double)big;
		re = (float)(log10((double)big) + (r > 0x1p-30 ? 0.5 * log1p(r * r) / LN10_D : 0.0));
	}

	float im = (float)(atan2((double)y, (double)x) / LN10_D);
	return CMPLXF(re, im);
}

weak_alias(clog10f, __clog10f);
