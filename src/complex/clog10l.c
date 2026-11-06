#define _GNU_SOURCE
#include "complex_impl.h"

#if LDBL_MANT_DIG == 53 && LDBL_MAX_EXP == 1024
long double complex clog10l(long double complex z)
{
	return clog10(z);
}
#else
#define LN10_L      2.302585092994045684017991454684364208L
#define PI_LN10_L   1.364376353841841347485783625431355770L
#define PI2_LN10_L  0.682188176920920673742891812715677885L
#define PI4_LN10_L  0.341094088460460336871445906357838942L
#define PI34_LN10_L 1.023282265381381010614337719073516827L

long double complex clog10l(long double complex z)
{
	long double x = creall(z);
	long double y = cimagl(z);

	if (isinf(x) || isinf(y)) {
		long double im;
		if (isinf(x)) {
			if (isnan(y))
				im = y;
			else if (isinf(y))
				im = copysignl(signbit(x) ? PI34_LN10_L : PI4_LN10_L, y);
			else
				im = signbit(x) ? copysignl(PI_LN10_L, y) : copysignl(0.0L, y);
		} else {
			im = isnan(x) ? x : copysignl(PI2_LN10_L, y);
		}
		return CMPLXL((long double)INFINITY, im);
	}

	if (isnan(x) || isnan(y)) {
		long double nanv = isnan(x) ? x : y;
		return CMPLXL(nanv, nanv);
	}

	long double ax = fabsl(x);
	long double ay = fabsl(y);
	long double big = ax >= ay ? ax : ay;
	long double small = ax >= ay ? ay : ax;

	if (big == 0.0L) {
		long double re = log10l(big);
		long double im = signbit(x) ? copysignl(PI_LN10_L, y) : copysignl(0.0L, y);
		return CMPLXL(re, im);
	}

	long double re;
	if (small == 0.0L) {
		re = log10l(big);
	} else if (big >= 0.5L && big <= 1.5L) {
		long double t = big < 0.85L
			? fmal(big, big, fmal(small, small, -1.0L))
			: fmal(big - 1.0L, big + 1.0L, small * small);
		re = 0.5L * log1pl(t) / LN10_L;
	} else {
		long double r = small / big;
		re = log10l(big) + (r > 0x1p-64L ? 0.5L * log1pl(r * r) / LN10_L : 0.0L);
	}

	long double im = atan2l(y, x) / LN10_L;
	return CMPLXL(re, im);
}
#endif

weak_alias(clog10l, __clog10l);
