#ifndef _COMPLEX_H
#define _COMPLEX_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define complex _Complex
#ifdef __GNUC__
#define _Complex_I (__extension__ (0.0f+1.0fi))
#else
#define _Complex_I (0.0f+1.0fi)
#endif
#define I _Complex_I

double complex cacos(double complex);
float complex cacosf(float complex);
long double complex cacosl(long double complex);

double complex casin(double complex);
float complex casinf(float complex);
long double complex casinl(long double complex);

double complex catan(double complex);
float complex catanf(float complex);
long double complex catanl(long double complex);

double complex ccos(double complex);
float complex ccosf(float complex);
long double complex ccosl(long double complex);

double complex csin(double complex);
float complex csinf(float complex);
long double complex csinl(long double complex);

double complex ctan(double complex);
float complex ctanf(float complex);
long double complex ctanl(long double complex);

double complex cacosh(double complex);
float complex cacoshf(float complex);
long double complex cacoshl(long double complex);

double complex casinh(double complex);
float complex casinhf(float complex);
long double complex casinhl(long double complex);

double complex catanh(double complex);
float complex catanhf(float complex);
long double complex catanhl(long double complex);

double complex ccosh(double complex);
float complex ccoshf(float complex);
long double complex ccoshl(long double complex);

double complex csinh(double complex);
float complex csinhf(float complex);
long double complex csinhl(long double complex);

double complex ctanh(double complex);
float complex ctanhf(float complex);
long double complex ctanhl(long double complex);

double complex cexp(double complex);
float complex cexpf(float complex);
long double complex cexpl(long double complex);

double complex clog(double complex);
float complex clogf(float complex);
long double complex clogl(long double complex);

double cabs(double complex);
float cabsf(float complex);
long double cabsl(long double complex);

double complex cpow(double complex, double complex);
float complex cpowf(float complex, float complex);
long double complex cpowl(long double complex, long double complex);

double complex csqrt(double complex);
float complex csqrtf(float complex);
long double complex csqrtl(long double complex);

double carg(double complex);
float cargf(float complex);
long double cargl(long double complex);

double cimag(double complex);
float cimagf(float complex);
long double cimagl(long double complex);

double complex conj(double complex);
float complex conjf(float complex);
long double complex conjl(long double complex);

double complex cproj(double complex);
float complex cprojf(float complex);
long double complex cprojl(long double complex);

double creal(double complex);
float crealf(float complex);
long double creall(long double complex);

#ifndef __cplusplus
#define __CIMAG(x, t) \
	(+(union { _Complex t __z; t __xy[2]; }){(_Complex t)(x)}.__xy[1])

#define creal(x) ((double)(x))
#define crealf(x) ((float)(x))
#define creall(x) ((long double)(x))

#define cimag(x) __CIMAG(x, double)
#define cimagf(x) __CIMAG(x, float)
#define cimagl(x) __CIMAG(x, long double)
#endif

#if __STDC_VERSION__ >= 201112L
#if defined(_Imaginary_I)
#define __CMPLX(x, y, t) ((t)(x) + _Imaginary_I*(t)(y))
#elif defined(__clang__)
#define __CMPLX(x, y, t) (+(_Complex t){ (t)(x), (t)(y) })
#else
#define __CMPLX(x, y, t) (__builtin_complex((t)(x), (t)(y)))
#endif
#define CMPLX(x, y) __CMPLX(x, y, double)
#define CMPLXF(x, y) __CMPLX(x, y, float)
#define CMPLXL(x, y) __CMPLX(x, y, long double)
#endif

#ifdef _GNU_SOURCE
double complex clog10(double complex);
double complex __clog10(double complex);
float complex clog10f(float complex);
float complex __clog10f(float complex);
long double complex clog10l(long double complex);
long double complex __clog10l(long double complex);
#endif

#if defined(_GNU_SOURCE) || defined(__STDC_WANT_IEC_60559_TYPES_EXT__) \
	|| defined(_ISOC23_SOURCE) || defined(_ISOC2X_SOURCE) \
	|| (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L)
#if defined(__FLOAT128__) || defined(__FLT128_MANT_DIG__) \
	|| (defined(__LDBL_MANT_DIG__) && __LDBL_MANT_DIG__ == 113)
#if defined(__clang__)
# ifdef __is_identifier
#  if __is_identifier(_Float128)
#   define __NEED_TYPEDEF_Float128 1
#  endif
# else
#  define __NEED_TYPEDEF_Float128 1
# endif
#elif defined(__GNUC__)
# ifdef __cplusplus
#  if __GNUC__ < 13
#   define __NEED_TYPEDEF_Float128 1
#  endif
# else
#  if __GNUC__ < 7
#   define __NEED_TYPEDEF_Float128 1
#  endif
# endif
#else
# define __NEED_TYPEDEF_Float128 1
#endif
#ifdef __NEED_TYPEDEF_Float128
# undef __NEED_TYPEDEF_Float128
# ifndef __DEFINED__Float128
#  define __DEFINED__Float128
#  if defined(__FLOAT128__) || defined(__SIZEOF_FLOAT128__)
__extension__ typedef __float128 _Float128;
#  else
typedef long double _Float128;
#  endif
# endif
#endif

#if defined(__GNUC__) || defined(__clang__)
__extension__ typedef _Complex float __attribute__((mode(TC))) __musl_cf128_t;
#else
typedef _Complex long double __musl_cf128_t;
#endif

#ifndef __cplusplus
#if (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L) \
	|| defined(_GNU_SOURCE) || defined(__STDC_WANT_IEC_60559_TYPES_EXT__)
#if defined(__clang__)
#define CMPLXF128(x, y) (+(__extension__ (union { __musl_cf128_t __z; _Float128 __xy[2]; }){ .__xy = { (_Float128)(x), (_Float128)(y) } }.__z))
#elif defined(_Imaginary_I)
#define CMPLXF128(x, y) ((_Float128)(x) + _Imaginary_I*(_Float128)(y))
#else
#define CMPLXF128(x, y) (__extension__ __builtin_complex((_Float128)(x), (_Float128)(y)))
#endif
#endif
#endif

_Float128 cabsf128(__musl_cf128_t);
__musl_cf128_t ccosf128(__musl_cf128_t);
__musl_cf128_t cexpf128(__musl_cf128_t);
__musl_cf128_t clogf128(__musl_cf128_t);
__musl_cf128_t csinf128(__musl_cf128_t);
__musl_cf128_t csqrtf128(__musl_cf128_t);
__musl_cf128_t ctanf128(__musl_cf128_t);
__musl_cf128_t cpowf128(__musl_cf128_t, __musl_cf128_t);
#endif
#endif

#ifdef __cplusplus
}
#endif
#endif
