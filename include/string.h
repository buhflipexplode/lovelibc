#ifndef	_STRING_H
#define	_STRING_H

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
#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)
#define __NEED_locale_t
#endif

#include <bits/alltypes.h>

void *memcpy (void *__restrict, const void *__restrict, size_t);
void *memmove (void *, const void *, size_t);
void *memset (void *, int, size_t);
int memcmp (const void *, const void *, size_t);
void *memchr (const void *, int, size_t);

char *strcpy (char *__restrict, const char *__restrict);
char *strncpy (char *__restrict, const char *__restrict, size_t);

char *strcat (char *__restrict, const char *__restrict);
char *strncat (char *__restrict, const char *__restrict, size_t);

int strcmp (const char *, const char *);
int strncmp (const char *, const char *, size_t);

int strcoll (const char *, const char *);
size_t strxfrm (char *__restrict, const char *__restrict, size_t);

char *strchr (const char *, int);
char *strrchr (const char *, int);

size_t strcspn (const char *, const char *);
size_t strspn (const char *, const char *);
char *strpbrk (const char *, const char *);
char *strstr (const char *, const char *);
char *strtok (char *__restrict, const char *__restrict);

size_t strlen (const char *);

char *strerror (int);

#if defined(_BSD_SOURCE) || defined(_GNU_SOURCE)
#include <strings.h>
#endif

#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)
char *strtok_r (char *__restrict, const char *__restrict, char **__restrict);
#ifdef _GNU_SOURCE
char *strerror_r (int, char *, size_t);
__REDIR(strerror_r, __gnu_strerror_r);
#else
int strerror_r (int, char *, size_t);
#endif
char *stpcpy(char *__restrict, const char *__restrict);
char *stpncpy(char *__restrict, const char *__restrict, size_t);
size_t strnlen (const char *, size_t);
char *strdup (const char *);
char *strndup (const char *, size_t);
char *strsignal(int);
char *strerror_l (int, locale_t);
int strcoll_l (const char *, const char *, locale_t);
size_t strxfrm_l (char *__restrict, const char *__restrict, size_t, locale_t);
void *memmem(const void *, size_t, const void *, size_t);
#endif

#if defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)
void *memccpy (void *__restrict, const void *__restrict, int, size_t);
#endif

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
char *strsep(char **, const char *);
size_t strlcat (char *, const char *, size_t);
size_t strlcpy (char *, const char *, size_t);
void explicit_bzero (void *, size_t);
#endif

#if defined(_ISOC23_SOURCE) || defined(_ISOC2X_SOURCE) \
 || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L) \
 || defined(_GNU_SOURCE) || defined(_BSD_SOURCE) || defined(_DEFAULT_SOURCE)
void *memset_explicit(void *, int, size_t);
#endif

#ifdef _GNU_SOURCE
#define	strdupa(x)	strcpy(alloca(strlen(x)+1),x)
int strverscmp (const char *, const char *);
char *strchrnul(const char *, int);
char *strcasestr(const char *, const char *);
void *memrchr(const void *, int, size_t);
void *mempcpy(void *, const void *, size_t);
#ifdef __cplusplus
}
extern "C++" {
void *rawmemchr(void *, int) __asm__("rawmemchr");
const void *rawmemchr(const void *, int) __asm__("rawmemchr");
}
extern "C" {
#else
void *rawmemchr(const void *, int);
#endif
const char *strerrordesc_np(int);
const char *strerrorname_np(int);
const char *sigabbrev_np(int);
const char *sigdescr_np(int);
#ifndef basename
char *basename(const char *) __asm__("__gnu_basename");
#endif
#endif

#ifdef __FORTIFY_LEVEL
void *__memcpy_chk(void *__restrict, const void *__restrict, size_t, size_t);
void *__memmove_chk(void *, const void *, size_t, size_t);
void *__memset_chk(void *, int, size_t, size_t);
char *__strcpy_chk(char *__restrict, const char *__restrict, size_t);
char *__strncpy_chk(char *__restrict, const char *__restrict, size_t, size_t);
char *__strcat_chk(char *__restrict, const char *__restrict, size_t);
char *__strncat_chk(char *__restrict, const char *__restrict, size_t, size_t);

void *__fortify_memcpy(void *__restrict, const void *__restrict, size_t) __asm__("memcpy");
void *__fortify_memmove(void *, const void *, size_t) __asm__("memmove");
void *__fortify_memset(void *, int, size_t) __asm__("memset");
char *__fortify_strcpy(char *__restrict, const char *__restrict) __asm__("strcpy");
char *__fortify_strncpy(char *__restrict, const char *__restrict, size_t) __asm__("strncpy");
char *__fortify_strcat(char *__restrict, const char *__restrict) __asm__("strcat");
char *__fortify_strncat(char *__restrict, const char *__restrict, size_t) __asm__("strncat");

__fortify_inline void *memcpy(void *__restrict const __d __fortify_pos0, const void *__restrict __s, size_t __n)
{
	size_t __sz = __bos0(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __memcpy_chk(__d, __s, __n, __sz);
	return __fortify_memcpy(__d, __s, __n);
}

__fortify_inline void *memmove(void *const __d __fortify_pos0, const void *__s, size_t __n)
{
	size_t __sz = __bos0(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __memmove_chk(__d, __s, __n, __sz);
	return __fortify_memmove(__d, __s, __n);
}

__fortify_inline void *memset(void *const __d __fortify_pos0, int __c, size_t __n)
{
	size_t __sz = __bos0(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __memset_chk(__d, __c, __n, __sz);
	return __fortify_memset(__d, __c, __n);
}

__fortify_inline char *strcpy(char *__restrict const __d __fortify_pos1, const char *__restrict __s)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1)
		return __strcpy_chk(__d, __s, __sz);
	return __fortify_strcpy(__d, __s);
}

__fortify_inline char *strncpy(char *__restrict const __d __fortify_pos1, const char *__restrict __s, size_t __n)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __strncpy_chk(__d, __s, __n, __sz);
	return __fortify_strncpy(__d, __s, __n);
}

__fortify_inline char *strcat(char *__restrict const __d __fortify_pos1, const char *__restrict __s)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1)
		return __strcat_chk(__d, __s, __sz);
	return __fortify_strcat(__d, __s);
}

__fortify_inline char *strncat(char *__restrict const __d __fortify_pos1, const char *__restrict __s, size_t __n)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1)
		return __strncat_chk(__d, __s, __n, __sz);
	return __fortify_strncat(__d, __s, __n);
}

#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)
char *__stpcpy_chk(char *__restrict, const char *__restrict, size_t);
char *__stpncpy_chk(char *__restrict, const char *__restrict, size_t, size_t);
char *__fortify_stpcpy(char *__restrict, const char *__restrict) __asm__("stpcpy");
char *__fortify_stpncpy(char *__restrict, const char *__restrict, size_t) __asm__("stpncpy");

__fortify_inline char *stpcpy(char *__restrict const __d __fortify_pos1, const char *__restrict __s)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1)
		return __stpcpy_chk(__d, __s, __sz);
	return __fortify_stpcpy(__d, __s);
}

__fortify_inline char *stpncpy(char *__restrict const __d __fortify_pos1, const char *__restrict __s, size_t __n)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __stpncpy_chk(__d, __s, __n, __sz);
	return __fortify_stpncpy(__d, __s, __n);
}
#endif

#if defined(_BSD_SOURCE) || defined(_GNU_SOURCE)
size_t __strlcat_chk(char *__restrict, const char *__restrict, size_t, size_t);
size_t __strlcpy_chk(char *__restrict, const char *__restrict, size_t, size_t);
void __explicit_bzero_chk(void *, size_t, size_t);

size_t __fortify_strlcat(char *, const char *, size_t) __asm__("strlcat");
size_t __fortify_strlcpy(char *, const char *, size_t) __asm__("strlcpy");
void __fortify_explicit_bzero(void *, size_t) __asm__("explicit_bzero");

__fortify_inline size_t strlcat(char *const __d __fortify_pos1, const char *__s, size_t __n)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1)
		return __strlcat_chk(__d, __s, __n, __sz);
	return __fortify_strlcat(__d, __s, __n);
}

__fortify_inline size_t strlcpy(char *const __d __fortify_pos1, const char *__s, size_t __n)
{
	size_t __sz = __bos(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __strlcpy_chk(__d, __s, __n, __sz);
	return __fortify_strlcpy(__d, __s, __n);
}

__fortify_inline void explicit_bzero(void *const __d __fortify_pos0, size_t __n)
{
	size_t __sz = __bos0(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz)) {
		__explicit_bzero_chk(__d, __n, __sz);
		return;
	}
	__fortify_explicit_bzero(__d, __n);
}
#endif

#ifdef _GNU_SOURCE
void *__mempcpy_chk(void *__restrict, const void *__restrict, size_t, size_t);
void *__fortify_mempcpy(void *, const void *, size_t) __asm__("mempcpy");

__fortify_inline void *mempcpy(void *const __d __fortify_pos0, const void *__s, size_t __n)
{
	size_t __sz = __bos0(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __mempcpy_chk(__d, __s, __n, __sz);
	return __fortify_mempcpy(__d, __s, __n);
}
#endif

#if defined(_ISOC23_SOURCE) || defined(_ISOC2X_SOURCE) \
 || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L) \
 || defined(_GNU_SOURCE) || defined(_BSD_SOURCE) || defined(_DEFAULT_SOURCE)
void *__memset_explicit_chk(void *, int, size_t, size_t);
void *__fortify_memset_explicit(void *, int, size_t) __asm__("memset_explicit");

__fortify_inline void *memset_explicit(void *const __d __fortify_pos0, int __c, size_t __n)
{
	size_t __sz = __bos0(__d);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n > __sz))
		return __memset_explicit_chk(__d, __c, __n, __sz);
	return __fortify_memset_explicit(__d, __c, __n);
}
#endif
#endif

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L
#define memchr(s, c, n) \
	_Generic(0 ? (s) : (volatile void *)1, \
		const volatile void *: (const void *)(memchr)((s), (c), (n)), \
		default: (memchr)((s), (c), (n)))
#define strchr(s, c) \
	_Generic(0 ? (s) : (volatile void *)1, \
		const volatile void *: (const char *)(strchr)((s), (c)), \
		default: (strchr)((s), (c)))
#define strpbrk(s, a) \
	_Generic(0 ? (s) : (volatile void *)1, \
		const volatile void *: (const char *)(strpbrk)((s), (a)), \
		default: (strpbrk)((s), (a)))
#define strrchr(s, c) \
	_Generic(0 ? (s) : (volatile void *)1, \
		const volatile void *: (const char *)(strrchr)((s), (c)), \
		default: (strrchr)((s), (c)))
#define strstr(h, n) \
	_Generic(0 ? (h) : (volatile void *)1, \
		const volatile void *: (const char *)(strstr)((h), (n)), \
		default: (strstr)((h), (n)))
#endif

#ifdef __cplusplus
}
#endif

#endif
