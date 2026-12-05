#ifndef _STDLIB_H
#define _STDLIB_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#if __cplusplus >= 201103L
#define NULL nullptr
#elif defined(__cplusplus)
#define NULL 0L
#else
#define NULL ((void*)0)
#endif

#define __NEED_size_t
#define __NEED_wchar_t
#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define __NEED_int32_t
#define __NEED_uint32_t
#define __NEED_key_t
#endif

#include <bits/alltypes.h>

int atoi (const char *);
long atol (const char *);
long long atoll (const char *);
double atof (const char *);

float strtof (const char *__restrict, char **__restrict);
double strtod (const char *__restrict, char **__restrict);
long double strtold (const char *__restrict, char **__restrict);

long strtol (const char *__restrict, char **__restrict, int);
unsigned long strtoul (const char *__restrict, char **__restrict, int);
long long strtoll (const char *__restrict, char **__restrict, int);
unsigned long long strtoull (const char *__restrict, char **__restrict, int);

int rand (void);
void srand (unsigned);

void *malloc (size_t);
void *calloc (size_t, size_t);
void *realloc (void *, size_t);
void free (void *);
void *aligned_alloc(size_t, size_t);

_Noreturn void abort (void);
int atexit (void (*) (void));
_Noreturn void exit (int);
_Noreturn void _Exit (int);
int at_quick_exit (void (*) (void));
_Noreturn void quick_exit (int);

char *getenv (const char *);

int system (const char *);

void *bsearch (const void *, const void *, size_t, size_t, int (*)(const void *, const void *));
void qsort (void *, size_t, size_t, int (*)(const void *, const void *));

int abs (int);
long labs (long);
long long llabs (long long);

typedef struct { int quot, rem; } div_t;
typedef struct { long quot, rem; } ldiv_t;
typedef struct { long long quot, rem; } lldiv_t;

div_t div (int, int);
ldiv_t ldiv (long, long);
lldiv_t lldiv (long long, long long);

int mblen (const char *, size_t);
int mbtowc (wchar_t *__restrict, const char *__restrict, size_t);
int wctomb (char *, wchar_t);
size_t mbstowcs (wchar_t *__restrict, const char *__restrict, size_t);
size_t wcstombs (char *__restrict, const wchar_t *__restrict, size_t);

#define EXIT_FAILURE 1
#define EXIT_SUCCESS 0

size_t __ctype_get_mb_cur_max(void);
#define MB_CUR_MAX (__ctype_get_mb_cur_max())

#define RAND_MAX (0x7fffffff)


#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)

#define WNOHANG    1
#define WUNTRACED  2

#define WEXITSTATUS(s) (((s) & 0xff00) >> 8)
#define WTERMSIG(s) ((s) & 0x7f)
#define WSTOPSIG(s) WEXITSTATUS(s)
#define WIFEXITED(s) (!WTERMSIG(s))
#define WIFSTOPPED(s) ((short)((((s)&0xffff)*0x10001U)>>8) > 0x7f00)
#define WIFSIGNALED(s) (((s)&0xffff)-1U < 0xffu)

int posix_memalign (void **, size_t, size_t);
int setenv (const char *, const char *, int);
int unsetenv (const char *);
int mkstemp (char *);
int mkostemp (char *, int);
char *mkdtemp (char *);
int getsubopt (char **, char *const *, char **);
int rand_r (unsigned *);

#endif


#if defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)
char *realpath (const char *__restrict, char *__restrict);
long int random (void);
void srandom (unsigned int);
char *initstate (unsigned int, char *, size_t);
char *setstate (char *);
int putenv (char *);
int posix_openpt (int);
int grantpt (int);
int unlockpt (int);
char *ptsname (int);
char *l64a (long);
long a64l (const char *);
void setkey (const char *);
double drand48 (void);
double erand48 (unsigned short [3]);
long int lrand48 (void);
long int nrand48 (unsigned short [3]);
long mrand48 (void);
long jrand48 (unsigned short [3]);
void srand48 (long);
unsigned short *seed48 (unsigned short [3]);
void lcong48 (unsigned short [7]);
#endif

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#include <alloca.h>
char *mktemp (char *);
int mkstemps (char *, int);
int mkostemps (char *, int, int);
void *valloc (size_t);
void *memalign(size_t, size_t);
int getloadavg(double *, int);
int clearenv(void);
int on_exit(void (*)(int, void *), void *);
#define WCOREDUMP(s) ((s) & 0x80)
#define WIFCONTINUED(s) ((s) == 0xffff)
void *reallocarray (void *, size_t, size_t);
void qsort_r (void *, size_t, size_t, int (*)(const void *, const void *, void *), void *);
struct random_data {
	int32_t *fptr;
	int32_t *rptr;
	int32_t *state;
	int rand_type;
	int rand_deg;
	int rand_sep;
	int32_t *end_ptr;
};
int random_r(struct random_data *__restrict, int32_t *__restrict);
int srandom_r(unsigned int, struct random_data *);
int initstate_r(unsigned int, char *__restrict, size_t, struct random_data *__restrict);
int setstate_r(char *__restrict, struct random_data *__restrict);
struct drand48_data {
	unsigned short int __x[3];
	unsigned short int __old_x[3];
	unsigned short int __c;
	unsigned short int __init;
	unsigned long long int __a;
};
int drand48_r(struct drand48_data *__restrict, double *__restrict);
int erand48_r(unsigned short int [3], struct drand48_data *__restrict, double *__restrict);
int lrand48_r(struct drand48_data *__restrict, long int *__restrict);
int nrand48_r(unsigned short int [3], struct drand48_data *__restrict, long int *__restrict);
int mrand48_r(struct drand48_data *__restrict, long int *__restrict);
int jrand48_r(unsigned short int [3], struct drand48_data *__restrict, long int *__restrict);
int srand48_r(long int, struct drand48_data *);
int seed48_r(unsigned short int [3], struct drand48_data *);
int lcong48_r(unsigned short int [7], struct drand48_data *);
uint32_t arc4random(void);
void arc4random_buf(void *, size_t);
uint32_t arc4random_uniform(uint32_t);
#endif

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE) \
	|| defined(_SVID_SOURCE) || defined(_DEFAULT_SOURCE)
int rpmatch(const char *);
#endif

#if defined(_ISOC23_SOURCE) || defined(_ISOC2X_SOURCE) \
	|| (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L) \
	|| defined(_GNU_SOURCE)
void free_sized(void *, size_t);
void free_aligned_sized(void *, size_t, size_t);
size_t memalignment(const void *);
#endif

#ifdef _GNU_SOURCE
int ptsname_r(int, char *, size_t);
int getpt(void);
char *ecvt(double, int, int *, int *);
char *fcvt(double, int, int *, int *);
char *gcvt(double, int, char *);
char *secure_getenv(const char *);
struct __locale_struct;
float strtof_l(const char *__restrict, char **__restrict, struct __locale_struct *);
double strtod_l(const char *__restrict, char **__restrict, struct __locale_struct *);
long double strtold_l(const char *__restrict, char **__restrict, struct __locale_struct *);
char *canonicalize_file_name(const char *);
#endif

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
char *qecvt(long double, int, int *, int *);
char *qfcvt(long double, int, int *, int *);
char *qgcvt(long double, int, char *);
#endif

#if defined(_LARGEFILE64_SOURCE)
int mkstemp64(char *);
#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
int mkstemps64(char *, int);
#endif
#ifdef _GNU_SOURCE
int mkostemp64(char *, int);
int mkostemps64(char *, int, int);
#endif
#endif

#if defined(_GNU_SOURCE) || defined(__STDC_WANT_IEC_60559_BFP_EXT__) \
	|| (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L)
int strfromd(char *__restrict, size_t, const char *__restrict, double);
int strfromf(char *__restrict, size_t, const char *__restrict, float);
int strfroml(char *__restrict, size_t, const char *__restrict, long double);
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
_Float128 strtof128(const char *__restrict, char **__restrict);
int strfromf128(char *__restrict, size_t, const char *__restrict, _Float128);
#ifdef _GNU_SOURCE
struct __locale_struct;
_Float128 strtof128_l(const char *__restrict, char **__restrict, struct __locale_struct *);
#endif
#endif
#endif

#if defined(_ISOC23_SOURCE) || defined(_ISOC2X_SOURCE) \
	|| (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L)
long __isoc23_strtol(const char *__restrict, char **__restrict, int);
unsigned long __isoc23_strtoul(const char *__restrict, char **__restrict, int);
long long __isoc23_strtoll(const char *__restrict, char **__restrict, int);
unsigned long long __isoc23_strtoull(const char *__restrict, char **__restrict, int);
long strtol(const char *__restrict, char **__restrict, int) __asm__("__isoc23_strtol");
unsigned long strtoul(const char *__restrict, char **__restrict, int) __asm__("__isoc23_strtoul");
long long strtoll(const char *__restrict, char **__restrict, int) __asm__("__isoc23_strtoll");
unsigned long long strtoull(const char *__restrict, char **__restrict, int) __asm__("__isoc23_strtoull");
#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
long long strtoq(const char *__restrict, char **__restrict, int) __asm__("__isoc23_strtoll");
unsigned long long strtouq(const char *__restrict, char **__restrict, int) __asm__("__isoc23_strtoull");
#endif
#ifdef _GNU_SOURCE
long __isoc23_strtol_l(const char *__restrict, char **__restrict, int, struct __locale_struct *);
unsigned long __isoc23_strtoul_l(const char *__restrict, char **__restrict, int, struct __locale_struct *);
long long __isoc23_strtoll_l(const char *__restrict, char **__restrict, int, struct __locale_struct *);
unsigned long long __isoc23_strtoull_l(const char *__restrict, char **__restrict, int, struct __locale_struct *);
long strtol_l(const char *__restrict, char **__restrict, int, struct __locale_struct *) __asm__("__isoc23_strtol_l");
unsigned long strtoul_l(const char *__restrict, char **__restrict, int, struct __locale_struct *) __asm__("__isoc23_strtoul_l");
long long strtoll_l(const char *__restrict, char **__restrict, int, struct __locale_struct *) __asm__("__isoc23_strtoll_l");
unsigned long long strtoull_l(const char *__restrict, char **__restrict, int, struct __locale_struct *) __asm__("__isoc23_strtoull_l");
#endif
#elif defined(_GNU_SOURCE)
struct __locale_struct;
long strtol_l(const char *__restrict, char **__restrict, int, struct __locale_struct *);
unsigned long strtoul_l(const char *__restrict, char **__restrict, int, struct __locale_struct *);
long long strtoll_l(const char *__restrict, char **__restrict, int, struct __locale_struct *);
unsigned long long strtoull_l(const char *__restrict, char **__restrict, int, struct __locale_struct *);
#endif

#ifdef __FORTIFY_LEVEL
int __ptsname_r_chk(int, char *, size_t, size_t);
int __wctomb_chk(char *, wchar_t, size_t);
size_t __mbstowcs_chk(wchar_t *__restrict, const char *__restrict, size_t, size_t);
size_t __wcstombs_chk(char *__restrict, const wchar_t *__restrict, size_t, size_t);

int __fortify_wctomb(char *, wchar_t) __asm__("wctomb");
size_t __fortify_mbstowcs(wchar_t *__restrict, const char *__restrict, size_t) __asm__("mbstowcs");
size_t __fortify_wcstombs(char *__restrict, const wchar_t *__restrict, size_t) __asm__("wcstombs");

__fortify_inline int wctomb(char *const __s __fortify_pos1, wchar_t __wc)
{
	size_t __sz = __bos(__s);
	/* MB_LEN_MAX is 4 across all supported targets without including <limits.h>. */
	if (__s && __sz != (size_t)-1 && 4 > __sz)
		return __wctomb_chk(__s, __wc, __sz);
	return __fortify_wctomb(__s, __wc);
}

__fortify_inline size_t mbstowcs(wchar_t *__restrict const __dst __fortify_pos1, const char *__restrict __src, size_t __n)
{
	size_t __sz = __bos(__dst);
	if (__dst && __sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz / sizeof(wchar_t)))
		return __mbstowcs_chk(__dst, __src, __n, __sz / sizeof(wchar_t));
	return __fortify_mbstowcs(__dst, __src, __n);
}

__fortify_inline size_t wcstombs(char *__restrict const __dst __fortify_pos1, const wchar_t *__restrict __src, size_t __n)
{
	size_t __sz = __bos(__dst);
	if (__dst && __sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __wcstombs_chk(__dst, __src, __n, __sz);
	return __fortify_wcstombs(__dst, __src, __n);
}

#if defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
char *__realpath_chk(const char *__restrict, char *__restrict, size_t);
char *__fortify_realpath(const char *__restrict, char *__restrict) __asm__("realpath");

__fortify_inline char *realpath(const char *__restrict __path, char *__restrict const __resolved __fortify_pos1)
{
	size_t __sz = __bos(__resolved);
	if (__resolved && __sz != (size_t)-1)
		return __realpath_chk(__path, __resolved, __sz);
	return __fortify_realpath(__path, __resolved);
}
#endif
#endif

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L
#define bsearch(k, b, n, sz, cmp) \
	_Generic(0 ? (b) : (volatile void *)1, \
		const volatile void *: (const void *)(bsearch)((k), (b), (n), (sz), (cmp)), \
		default: (bsearch)((k), (b), (n), (sz), (cmp)))
#endif

#ifdef __cplusplus
}
#endif

#endif
