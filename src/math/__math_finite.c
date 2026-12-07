#define _GNU_SOURCE
#include <math.h>

/*
 * Compatibility entry points for binaries compiled with -ffinite-math-only
 * against older math headers that redirected calls to __<fn>_finite symbols.
 */
#define FINITE_1(name) \
	double __##name##_finite(double x) { return name(x); }
#define FINITE_1F(name) \
	float __##name##f_finite(float x) { return name##f(x); }
#define FINITE_1L(name) \
	long double __##name##l_finite(long double x) { return name##l(x); }
#define FINITE_1_ALL(name) FINITE_1(name) FINITE_1F(name) FINITE_1L(name)

#define FINITE_2(name) \
	double __##name##_finite(double x, double y) { return name(x, y); }
#define FINITE_2F(name) \
	float __##name##f_finite(float x, float y) { return name##f(x, y); }
#define FINITE_2L(name) \
	long double __##name##l_finite(long double x, long double y) { return name##l(x, y); }
#define FINITE_2_ALL(name) FINITE_2(name) FINITE_2F(name) FINITE_2L(name)

FINITE_1_ALL(acos)
FINITE_1_ALL(acosh)
FINITE_1_ALL(asin)
FINITE_1_ALL(atanh)
FINITE_1_ALL(cosh)
FINITE_1_ALL(exp)
FINITE_1_ALL(exp2)
FINITE_1_ALL(exp10)
FINITE_1_ALL(j0)
FINITE_1_ALL(j1)
FINITE_1_ALL(log)
FINITE_1_ALL(log2)
FINITE_1_ALL(log10)
FINITE_1_ALL(sinh)
FINITE_1_ALL(sqrt)
FINITE_1_ALL(y0)
FINITE_1_ALL(y1)

FINITE_2_ALL(atan2)
FINITE_2_ALL(fmod)
FINITE_2_ALL(hypot)
FINITE_2_ALL(pow)
FINITE_2_ALL(remainder)

FINITE_2(scalb)
FINITE_2F(scalb)

double __jn_finite(int n, double x) { return jn(n, x); }
float __jnf_finite(int n, float x) { return jnf(n, x); }
long double __jnl_finite(int n, long double x) { return jnl(n, x); }
double __yn_finite(int n, double x) { return yn(n, x); }
float __ynf_finite(int n, float x) { return ynf(n, x); }
long double __ynl_finite(int n, long double x) { return ynl(n, x); }
double __lgamma_r_finite(double x, int *signp) { return lgamma_r(x, signp); }
float __lgammaf_r_finite(float x, int *signp) { return lgammaf_r(x, signp); }
long double __lgammal_r_finite(long double x, int *signp) { return lgammal_r(x, signp); }
