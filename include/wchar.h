#ifndef _WCHAR_H
#define _WCHAR_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_FILE
#define __NEED___isoc_va_list
#define __NEED_size_t
#define __NEED_wchar_t
#define __NEED_wint_t
#define __NEED_mbstate_t

#if __STDC_VERSION__ < 201112L
#define __NEED_struct__IO_FILE
#endif

#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define __NEED_locale_t
#define __NEED_va_list
#endif

#if defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define __NEED_wctype_t
#endif

#include <bits/alltypes.h>

#if L'\0'-1 > 0
#define WCHAR_MAX (0xffffffffu+L'\0')
#define WCHAR_MIN (0+L'\0')
#else
#define WCHAR_MAX (0x7fffffff+L'\0')
#define WCHAR_MIN (-1-0x7fffffff+L'\0')
#endif

#if __cplusplus >= 201103L
#define NULL nullptr
#elif defined(__cplusplus)
#define NULL 0L
#else
#define NULL ((void*)0)
#endif

#undef WEOF
#define WEOF 0xffffffffU

wchar_t *wcscpy (wchar_t *__restrict, const wchar_t *__restrict);
wchar_t *wcsncpy (wchar_t *__restrict, const wchar_t *__restrict, size_t);

wchar_t *wcscat (wchar_t *__restrict, const wchar_t *__restrict);
wchar_t *wcsncat (wchar_t *__restrict, const wchar_t *__restrict, size_t);

int wcscmp (const wchar_t *, const wchar_t *);
int wcsncmp (const wchar_t *, const wchar_t *, size_t);

int wcscoll(const wchar_t *, const wchar_t *);
size_t wcsxfrm (wchar_t *__restrict, const wchar_t *__restrict, size_t);

wchar_t *wcschr (const wchar_t *, wchar_t);
wchar_t *wcsrchr (const wchar_t *, wchar_t);

size_t wcscspn (const wchar_t *, const wchar_t *);
size_t wcsspn (const wchar_t *, const wchar_t *);
wchar_t *wcspbrk (const wchar_t *, const wchar_t *);

wchar_t *wcstok (wchar_t *__restrict, const wchar_t *__restrict, wchar_t **__restrict);

size_t wcslen (const wchar_t *);

wchar_t *wcsstr (const wchar_t *__restrict, const wchar_t *__restrict);
wchar_t *wcswcs (const wchar_t *, const wchar_t *);

wchar_t *wmemchr (const wchar_t *, wchar_t, size_t);
int wmemcmp (const wchar_t *, const wchar_t *, size_t);
wchar_t *wmemcpy (wchar_t *__restrict, const wchar_t *__restrict, size_t);
wchar_t *wmemmove (wchar_t *, const wchar_t *, size_t);
wchar_t *wmemset (wchar_t *, wchar_t, size_t);

wint_t btowc (int);
int wctob (wint_t);

int mbsinit (const mbstate_t *);
size_t mbrtowc (wchar_t *__restrict, const char *__restrict, size_t, mbstate_t *__restrict);
size_t wcrtomb (char *__restrict, wchar_t, mbstate_t *__restrict);

size_t mbrlen (const char *__restrict, size_t, mbstate_t *__restrict);

size_t mbsrtowcs (wchar_t *__restrict, const char **__restrict, size_t, mbstate_t *__restrict);
size_t wcsrtombs (char *__restrict, const wchar_t **__restrict, size_t, mbstate_t *__restrict);

float wcstof (const wchar_t *__restrict, wchar_t **__restrict);
double wcstod (const wchar_t *__restrict, wchar_t **__restrict);
long double wcstold (const wchar_t *__restrict, wchar_t **__restrict);

long wcstol (const wchar_t *__restrict, wchar_t **__restrict, int);
unsigned long wcstoul (const wchar_t *__restrict, wchar_t **__restrict, int);

long long wcstoll (const wchar_t *__restrict, wchar_t **__restrict, int);
unsigned long long wcstoull (const wchar_t *__restrict, wchar_t **__restrict, int);



int fwide (FILE *, int);


int wprintf (const wchar_t *__restrict, ...);
int fwprintf (FILE *__restrict, const wchar_t *__restrict, ...);
int swprintf (wchar_t *__restrict, size_t, const wchar_t *__restrict, ...);

int vwprintf (const wchar_t *__restrict, __isoc_va_list);
int vfwprintf (FILE *__restrict, const wchar_t *__restrict, __isoc_va_list);
int vswprintf (wchar_t *__restrict, size_t, const wchar_t *__restrict, __isoc_va_list);

int wscanf (const wchar_t *__restrict, ...);
int fwscanf (FILE *__restrict, const wchar_t *__restrict, ...);
int swscanf (const wchar_t *__restrict, const wchar_t *__restrict, ...);

int vwscanf (const wchar_t *__restrict, __isoc_va_list);
int vfwscanf (FILE *__restrict, const wchar_t *__restrict, __isoc_va_list);
int vswscanf (const wchar_t *__restrict, const wchar_t *__restrict, __isoc_va_list);

wint_t fgetwc (FILE *);
wint_t getwc (FILE *);
wint_t getwchar (void);

wint_t fputwc (wchar_t, FILE *);
wint_t putwc (wchar_t, FILE *);
wint_t putwchar (wchar_t);

wchar_t *fgetws (wchar_t *__restrict, int, FILE *__restrict);
int fputws (const wchar_t *__restrict, FILE *__restrict);

wint_t ungetwc (wint_t, FILE *);

struct tm;
size_t wcsftime (wchar_t *__restrict, size_t, const wchar_t *__restrict, const struct tm *__restrict);

#undef iswdigit

#if defined(_GNU_SOURCE)
wint_t fgetwc_unlocked (FILE *);
wint_t getwc_unlocked (FILE *);
wint_t getwchar_unlocked (void);
wint_t fputwc_unlocked (wchar_t, FILE *);
wint_t putwc_unlocked (wchar_t, FILE *);
wint_t putwchar_unlocked (wchar_t);
wchar_t *fgetws_unlocked (wchar_t *__restrict, int, FILE *__restrict);
int fputws_unlocked (const wchar_t *__restrict, FILE *__restrict);
#endif

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
size_t wcsftime_l (wchar_t *__restrict, size_t, const wchar_t *__restrict, const struct tm *__restrict, locale_t);
#endif

#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE)  || defined(_BSD_SOURCE)
FILE *open_wmemstream(wchar_t **, size_t *);
size_t mbsnrtowcs(wchar_t *__restrict, const char **__restrict, size_t, size_t, mbstate_t *__restrict);
size_t wcsnrtombs(char *__restrict, const wchar_t **__restrict, size_t, size_t, mbstate_t *__restrict);
wchar_t *wcsdup(const wchar_t *);
size_t wcsnlen (const wchar_t *, size_t);
wchar_t *wcpcpy (wchar_t *__restrict, const wchar_t *__restrict);
wchar_t *wcpncpy (wchar_t *__restrict, const wchar_t *__restrict, size_t);
int wcscasecmp(const wchar_t *, const wchar_t *);
int wcscasecmp_l(const wchar_t *, const wchar_t *, locale_t);
int wcsncasecmp(const wchar_t *, const wchar_t *, size_t);
int wcsncasecmp_l(const wchar_t *, const wchar_t *, size_t, locale_t);
int wcscoll_l(const wchar_t *, const wchar_t *, locale_t);
size_t wcsxfrm_l(wchar_t *__restrict, const wchar_t *__restrict, size_t, locale_t);
#endif

#if defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
int wcwidth (wchar_t);
int wcswidth (const wchar_t *, size_t);
int       iswalnum(wint_t);
int       iswalpha(wint_t);
int       iswblank(wint_t);
int       iswcntrl(wint_t);
int       iswdigit(wint_t);
int       iswgraph(wint_t);
int       iswlower(wint_t);
int       iswprint(wint_t);
int       iswpunct(wint_t);
int       iswspace(wint_t);
int       iswupper(wint_t);
int       iswxdigit(wint_t);
int       iswctype(wint_t, wctype_t);
wint_t    towlower(wint_t);
wint_t    towupper(wint_t);
wctype_t  wctype(const char *);

#ifndef __cplusplus
#undef iswdigit
#define iswdigit(a) (0 ? iswdigit(a) : ((unsigned)(a)-'0') < 10)
#endif
#endif

#if defined(_DEFAULT_SOURCE) || defined(_BSD_SOURCE) || defined(_GNU_SOURCE) \
 || (defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE+0 >= 202405L) \
 || (defined(_XOPEN_SOURCE) && _XOPEN_SOURCE+0 >= 800)
size_t wcslcpy(wchar_t *__restrict, const wchar_t *__restrict, size_t);
size_t wcslcat(wchar_t *__restrict, const wchar_t *__restrict, size_t);
#endif

#ifdef __FORTIFY_LEVEL
wchar_t *__wmemcpy_chk(wchar_t *__restrict, const wchar_t *__restrict, size_t, size_t);
wchar_t *__wmemmove_chk(wchar_t *, const wchar_t *, size_t, size_t);
wchar_t *__wmemset_chk(wchar_t *, wchar_t, size_t, size_t);
wchar_t *__wcscpy_chk(wchar_t *__restrict, const wchar_t *__restrict, size_t);
wchar_t *__wcsncpy_chk(wchar_t *__restrict, const wchar_t *__restrict, size_t, size_t);
wchar_t *__wcscat_chk(wchar_t *__restrict, const wchar_t *__restrict, size_t);
wchar_t *__wcsncat_chk(wchar_t *__restrict, const wchar_t *__restrict, size_t, size_t);
int __swprintf_chk(wchar_t *__restrict, size_t, int, size_t, const wchar_t *__restrict, ...);
int __vswprintf_chk(wchar_t *__restrict, size_t, int, size_t, const wchar_t *__restrict, __isoc_va_list);
wchar_t *__fgetws_chk(wchar_t *__restrict, size_t, int, FILE *__restrict);
size_t __wcrtomb_chk(char *__restrict, wchar_t, mbstate_t *__restrict, size_t);
size_t __mbsrtowcs_chk(wchar_t *__restrict, const char **__restrict, size_t, mbstate_t *__restrict, size_t);
size_t __wcsrtombs_chk(char *__restrict, const wchar_t **__restrict, size_t, mbstate_t *__restrict, size_t);

wchar_t *__fortify_wmemcpy(wchar_t *__restrict, const wchar_t *__restrict, size_t) __asm__("wmemcpy");
wchar_t *__fortify_wmemmove(wchar_t *, const wchar_t *, size_t) __asm__("wmemmove");
wchar_t *__fortify_wmemset(wchar_t *, wchar_t, size_t) __asm__("wmemset");
wchar_t *__fortify_wcscpy(wchar_t *__restrict, const wchar_t *__restrict) __asm__("wcscpy");
wchar_t *__fortify_wcsncpy(wchar_t *__restrict, const wchar_t *__restrict, size_t) __asm__("wcsncpy");
wchar_t *__fortify_wcscat(wchar_t *__restrict, const wchar_t *__restrict) __asm__("wcscat");
wchar_t *__fortify_wcsncat(wchar_t *__restrict, const wchar_t *__restrict, size_t) __asm__("wcsncat");
int __fortify_swprintf(wchar_t *__restrict, size_t, const wchar_t *__restrict, ...) __asm__("swprintf");
int __fortify_vswprintf(wchar_t *__restrict, size_t, const wchar_t *__restrict, __isoc_va_list) __asm__("vswprintf");
wchar_t *__fortify_fgetws(wchar_t *__restrict, int, FILE *__restrict) __asm__("fgetws");
size_t __fortify_wcrtomb(char *__restrict, wchar_t, mbstate_t *__restrict) __asm__("wcrtomb");
size_t __fortify_mbsrtowcs(wchar_t *__restrict, const char **__restrict, size_t, mbstate_t *__restrict) __asm__("mbsrtowcs");
size_t __fortify_wcsrtombs(char *__restrict, const wchar_t **__restrict, size_t, mbstate_t *__restrict) __asm__("wcsrtombs");

__fortify_inline wchar_t *wmemcpy(wchar_t *__restrict const __d __fortify_pos0, const wchar_t *__restrict __s, size_t __n)
{
	size_t __sz = __bos0(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz / sizeof(wchar_t)))
		return __wmemcpy_chk(__d, __s, __n, __sz / sizeof(wchar_t));
	return __fortify_wmemcpy(__d, __s, __n);
}

__fortify_inline wchar_t *wmemmove(wchar_t *const __d __fortify_pos0, const wchar_t *__s, size_t __n)
{
	size_t __sz = __bos0(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz / sizeof(wchar_t)))
		return __wmemmove_chk(__d, __s, __n, __sz / sizeof(wchar_t));
	return __fortify_wmemmove(__d, __s, __n);
}

__fortify_inline wchar_t *wmemset(wchar_t *const __d __fortify_pos0, wchar_t __c, size_t __n)
{
	size_t __sz = __bos0(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz / sizeof(wchar_t)))
		return __wmemset_chk(__d, __c, __n, __sz / sizeof(wchar_t));
	return __fortify_wmemset(__d, __c, __n);
}

__fortify_inline wchar_t *wcscpy(wchar_t *__restrict const __d __fortify_pos1, const wchar_t *__restrict __s)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1)
		return __wcscpy_chk(__d, __s, __sz / sizeof(wchar_t));
	return __fortify_wcscpy(__d, __s);
}

__fortify_inline wchar_t *wcsncpy(wchar_t *__restrict const __d __fortify_pos1, const wchar_t *__restrict __s, size_t __n)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz / sizeof(wchar_t)))
		return __wcsncpy_chk(__d, __s, __n, __sz / sizeof(wchar_t));
	return __fortify_wcsncpy(__d, __s, __n);
}

__fortify_inline wchar_t *wcscat(wchar_t *__restrict const __d __fortify_pos1, const wchar_t *__restrict __s)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1)
		return __wcscat_chk(__d, __s, __sz / sizeof(wchar_t));
	return __fortify_wcscat(__d, __s);
}

__fortify_inline wchar_t *wcsncat(wchar_t *__restrict const __d __fortify_pos1, const wchar_t *__restrict __s, size_t __n)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1)
		return __wcsncat_chk(__d, __s, __n, __sz / sizeof(wchar_t));
	return __fortify_wcsncat(__d, __s, __n);
}

__fortify_inline int vswprintf(wchar_t *__restrict const __s __fortify_pos1, size_t __n, const wchar_t *__restrict __fmt, __isoc_va_list __ap)
{
	size_t __sz = __bos(__s);
#if __FORTIFY_LEVEL < 2
	if (__sz == (size_t)-1 || (__builtin_constant_p(__n) && __n <= __sz / sizeof(wchar_t)))
		return __fortify_vswprintf(__s, __n, __fmt, __ap);
#endif
	return __vswprintf_chk(__s, __n, __FORTIFY_LEVEL - 1, __sz / sizeof(wchar_t), __fmt, __ap);
}

__fortify_inline int swprintf(wchar_t *__restrict const __s __fortify_pos1, size_t __n, const wchar_t *__restrict __fmt, ...)
{
	size_t __sz = __bos(__s);
#ifdef __clang__
	__builtin_va_list __ap;
	int __r;
	__builtin_va_start(__ap, __fmt);
#if __FORTIFY_LEVEL < 2
	if (__sz == (size_t)-1 || (__builtin_constant_p(__n) && __n <= __sz / sizeof(wchar_t)))
		__r = __fortify_vswprintf(__s, __n, __fmt, __ap);
	else
#endif
		__r = __vswprintf_chk(__s, __n, __FORTIFY_LEVEL - 1, __sz / sizeof(wchar_t), __fmt, __ap);
	__builtin_va_end(__ap);
	return __r;
#else
#if __FORTIFY_LEVEL < 2
	if (__sz == (size_t)-1 || (__builtin_constant_p(__n) && __n <= __sz / sizeof(wchar_t)))
		return __fortify_swprintf(__s, __n, __fmt, __builtin_va_arg_pack());
#endif
	return __swprintf_chk(__s, __n, __FORTIFY_LEVEL - 1, __sz / sizeof(wchar_t), __fmt, __builtin_va_arg_pack());
#endif
}

__fortify_inline wchar_t *fgetws(wchar_t *__restrict const __s __fortify_pos1, int __n, FILE *__restrict __fp)
{
	size_t __sz = __bos(__s);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n < 0 || (size_t)__n > __sz / sizeof(wchar_t)))
		return __fgetws_chk(__s, __sz / sizeof(wchar_t), __n, __fp);
	return __fortify_fgetws(__s, __n, __fp);
}

__fortify_inline size_t wcrtomb(char *__restrict const __s __fortify_pos1, wchar_t __wc, mbstate_t *__restrict __ps)
{
	size_t __sz = __bos(__s);
	/* MB_LEN_MAX is 4 across all supported targets without including <limits.h>. */
	if (__s && __sz != (size_t)-1 && 4 > __sz)
		return __wcrtomb_chk(__s, __wc, __ps, __sz);
	return __fortify_wcrtomb(__s, __wc, __ps);
}

__fortify_inline size_t mbsrtowcs(wchar_t *__restrict const __dst __fortify_pos1, const char **__restrict __src, size_t __n, mbstate_t *__restrict __ps)
{
	size_t __sz = __bos(__dst);
	if (__dst && __sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz / sizeof(wchar_t)))
		return __mbsrtowcs_chk(__dst, __src, __n, __ps, __sz / sizeof(wchar_t));
	return __fortify_mbsrtowcs(__dst, __src, __n, __ps);
}

__fortify_inline size_t wcsrtombs(char *__restrict const __dst __fortify_pos1, const wchar_t **__restrict __src, size_t __n, mbstate_t *__restrict __ps)
{
	size_t __sz = __bos(__dst);
	if (__dst && __sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __wcsrtombs_chk(__dst, __src, __n, __ps, __sz);
	return __fortify_wcsrtombs(__dst, __src, __n, __ps);
}

#if __FORTIFY_LEVEL >= 2
int __wprintf_chk(int, const wchar_t *__restrict, ...);
int __fwprintf_chk(FILE *__restrict, int, const wchar_t *__restrict, ...);
int __vwprintf_chk(int, const wchar_t *__restrict, __isoc_va_list);
int __vfwprintf_chk(FILE *__restrict, int, const wchar_t *__restrict, __isoc_va_list);

__fortify_gnu_inline int vwprintf(const wchar_t *__restrict __fmt, __isoc_va_list __ap)
{
	return __vwprintf_chk(__FORTIFY_LEVEL - 1, __fmt, __ap);
}

__fortify_gnu_inline int vfwprintf(FILE *__restrict __fp, const wchar_t *__restrict __fmt, __isoc_va_list __ap)
{
	return __vfwprintf_chk(__fp, __FORTIFY_LEVEL - 1, __fmt, __ap);
}

__fortify_gnu_inline int wprintf(const wchar_t *__restrict __fmt, ...)
{
#ifdef __clang__
	__builtin_va_list __ap;
	int __r;
	__builtin_va_start(__ap, __fmt);
	__r = __vwprintf_chk(__FORTIFY_LEVEL - 1, __fmt, __ap);
	__builtin_va_end(__ap);
	return __r;
#else
	return __wprintf_chk(__FORTIFY_LEVEL - 1, __fmt, __builtin_va_arg_pack());
#endif
}

__fortify_gnu_inline int fwprintf(FILE *__restrict __fp, const wchar_t *__restrict __fmt, ...)
{
#ifdef __clang__
	__builtin_va_list __ap;
	int __r;
	__builtin_va_start(__ap, __fmt);
	__r = __vfwprintf_chk(__fp, __FORTIFY_LEVEL - 1, __fmt, __ap);
	__builtin_va_end(__ap);
	return __r;
#else
	return __fwprintf_chk(__fp, __FORTIFY_LEVEL - 1, __fmt, __builtin_va_arg_pack());
#endif
}
#endif

#ifdef _GNU_SOURCE
wchar_t *__fgetws_unlocked_chk(wchar_t *__restrict, size_t, int, FILE *__restrict);
wchar_t *__fortify_fgetws_unlocked(wchar_t *__restrict, int, FILE *__restrict) __asm__("fgetws_unlocked");

__fortify_inline wchar_t *fgetws_unlocked(wchar_t *__restrict const __s __fortify_pos1, int __n, FILE *__restrict __fp)
{
	size_t __sz = __bos(__s);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n < 0 || (size_t)__n > __sz / sizeof(wchar_t)))
		return __fgetws_unlocked_chk(__s, __sz / sizeof(wchar_t), __n, __fp);
	return __fortify_fgetws_unlocked(__s, __n, __fp);
}
#endif

#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
size_t __mbsnrtowcs_chk(wchar_t *__restrict, const char **__restrict, size_t, size_t, mbstate_t *__restrict, size_t);
size_t __wcsnrtombs_chk(char *__restrict, const wchar_t **__restrict, size_t, size_t, mbstate_t *__restrict, size_t);
wchar_t *__wcpcpy_chk(wchar_t *__restrict, const wchar_t *__restrict, size_t);
wchar_t *__wcpncpy_chk(wchar_t *__restrict, const wchar_t *__restrict, size_t, size_t);

size_t __fortify_mbsnrtowcs(wchar_t *__restrict, const char **__restrict, size_t, size_t, mbstate_t *__restrict) __asm__("mbsnrtowcs");
size_t __fortify_wcsnrtombs(char *__restrict, const wchar_t **__restrict, size_t, size_t, mbstate_t *__restrict) __asm__("wcsnrtombs");
wchar_t *__fortify_wcpcpy(wchar_t *__restrict, const wchar_t *__restrict) __asm__("wcpcpy");
wchar_t *__fortify_wcpncpy(wchar_t *__restrict, const wchar_t *__restrict, size_t) __asm__("wcpncpy");

__fortify_inline size_t mbsnrtowcs(wchar_t *__restrict const __dst __fortify_pos1, const char **__restrict __src, size_t __nmc, size_t __n, mbstate_t *__restrict __ps)
{
	size_t __sz = __bos(__dst);
	if (__dst && __sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz / sizeof(wchar_t)))
		return __mbsnrtowcs_chk(__dst, __src, __nmc, __n, __ps, __sz / sizeof(wchar_t));
	return __fortify_mbsnrtowcs(__dst, __src, __nmc, __n, __ps);
}

__fortify_inline size_t wcsnrtombs(char *__restrict const __dst __fortify_pos1, const wchar_t **__restrict __src, size_t __nwc, size_t __n, mbstate_t *__restrict __ps)
{
	size_t __sz = __bos(__dst);
	if (__dst && __sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __wcsnrtombs_chk(__dst, __src, __nwc, __n, __ps, __sz);
	return __fortify_wcsnrtombs(__dst, __src, __nwc, __n, __ps);
}

__fortify_inline wchar_t *wcpcpy(wchar_t *__restrict const __d __fortify_pos1, const wchar_t *__restrict __s)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1)
		return __wcpcpy_chk(__d, __s, __sz / sizeof(wchar_t));
	return __fortify_wcpcpy(__d, __s);
}

__fortify_inline wchar_t *wcpncpy(wchar_t *__restrict const __d __fortify_pos1, const wchar_t *__restrict __s, size_t __n)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz / sizeof(wchar_t)))
		return __wcpncpy_chk(__d, __s, __n, __sz / sizeof(wchar_t));
	return __fortify_wcpncpy(__d, __s, __n);
}
#endif
#endif

#if defined(_ISOC23_SOURCE) || defined(_ISOC2X_SOURCE) \
	|| (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L)
long __isoc23_wcstol(const wchar_t *__restrict, wchar_t **__restrict, int);
unsigned long __isoc23_wcstoul(const wchar_t *__restrict, wchar_t **__restrict, int);
long long __isoc23_wcstoll(const wchar_t *__restrict, wchar_t **__restrict, int);
unsigned long long __isoc23_wcstoull(const wchar_t *__restrict, wchar_t **__restrict, int);
__REDIR(wcstol, __isoc23_wcstol);
__REDIR(wcstoul, __isoc23_wcstoul);
__REDIR(wcstoll, __isoc23_wcstoll);
__REDIR(wcstoull, __isoc23_wcstoull);
#ifdef _GNU_SOURCE
long __isoc23_wcstol_l(const wchar_t *__restrict, wchar_t **__restrict, int, locale_t);
unsigned long __isoc23_wcstoul_l(const wchar_t *__restrict, wchar_t **__restrict, int, locale_t);
long long __isoc23_wcstoll_l(const wchar_t *__restrict, wchar_t **__restrict, int, locale_t);
unsigned long long __isoc23_wcstoull_l(const wchar_t *__restrict, wchar_t **__restrict, int, locale_t);
long wcstol_l(const wchar_t *__restrict, wchar_t **__restrict, int, locale_t) __asm__("__isoc23_wcstol_l");
unsigned long wcstoul_l(const wchar_t *__restrict, wchar_t **__restrict, int, locale_t) __asm__("__isoc23_wcstoul_l");
long long wcstoll_l(const wchar_t *__restrict, wchar_t **__restrict, int, locale_t) __asm__("__isoc23_wcstoll_l");
unsigned long long wcstoull_l(const wchar_t *__restrict, wchar_t **__restrict, int, locale_t) __asm__("__isoc23_wcstoull_l");
#endif
int __isoc23_wscanf(const wchar_t *__restrict, ...);
int __isoc23_fwscanf(FILE *__restrict, const wchar_t *__restrict, ...);
int __isoc23_swscanf(const wchar_t *__restrict, const wchar_t *__restrict, ...);
int __isoc23_vwscanf(const wchar_t *__restrict, __isoc_va_list);
int __isoc23_vfwscanf(FILE *__restrict, const wchar_t *__restrict, __isoc_va_list);
int __isoc23_vswscanf(const wchar_t *__restrict, const wchar_t *__restrict, __isoc_va_list);
__REDIR(wscanf, __isoc23_wscanf);
__REDIR(fwscanf, __isoc23_fwscanf);
__REDIR(swscanf, __isoc23_swscanf);
__REDIR(vwscanf, __isoc23_vwscanf);
__REDIR(vfwscanf, __isoc23_vfwscanf);
__REDIR(vswscanf, __isoc23_vswscanf);
#endif

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L
#define wcschr(s, wc) \
	_Generic(0 ? (s) : (volatile void *)1, \
		const volatile void *: (const wchar_t *)(wcschr)((s), (wc)), \
		default: (wcschr)((s), (wc)))
#define wcspbrk(s, a) \
	_Generic(0 ? (s) : (volatile void *)1, \
		const volatile void *: (const wchar_t *)(wcspbrk)((s), (a)), \
		default: (wcspbrk)((s), (a)))
#define wcsrchr(s, wc) \
	_Generic(0 ? (s) : (volatile void *)1, \
		const volatile void *: (const wchar_t *)(wcsrchr)((s), (wc)), \
		default: (wcsrchr)((s), (wc)))
#define wcsstr(h, n) \
	_Generic(0 ? (h) : (volatile void *)1, \
		const volatile void *: (const wchar_t *)(wcsstr)((h), (n)), \
		default: (wcsstr)((h), (n)))
#define wmemchr(s, wc, n) \
	_Generic(0 ? (s) : (volatile void *)1, \
		const volatile void *: (const wchar_t *)(wmemchr)((s), (wc), (n)), \
		default: (wmemchr)((s), (wc), (n)))
#endif

#ifdef __cplusplus
}
#endif

#endif
