#ifndef _STDIO_H
#define _STDIO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_FILE
#define __NEED___isoc_va_list
#define __NEED_size_t

#if __STDC_VERSION__ < 201112L
#define __NEED_struct__IO_FILE
#endif

#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)
#define __NEED_ssize_t
#define __NEED_off_t
#define __NEED_va_list
#endif

#if defined(_LARGEFILE_SOURCE) || defined(_LARGEFILE64_SOURCE)
#define __NEED_off_t
#endif

#include <bits/alltypes.h>

#if __cplusplus >= 201103L
#define NULL nullptr
#elif defined(__cplusplus)
#define NULL 0L
#else
#define NULL ((void*)0)
#endif

#undef EOF
#define EOF (-1)

#undef SEEK_SET
#undef SEEK_CUR
#undef SEEK_END
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#ifdef _GNU_SOURCE
#undef SEEK_DATA
#undef SEEK_HOLE
#define SEEK_DATA 3
#define SEEK_HOLE 4
#endif

#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2

#define BUFSIZ 1024
#define FILENAME_MAX 4096
#define FOPEN_MAX 1000
#define TMP_MAX 10000
#define L_tmpnam 20

typedef union _G_fpos64_t {
	char __opaque[16];
	long long __lldata;
	double __align;
} fpos_t;

extern FILE *const stdin;
extern FILE *const stdout;
extern FILE *const stderr;

#define stdin  stdin
#define stdout stdout
#define stderr stderr

FILE *fopen(const char *__restrict, const char *__restrict);
FILE *freopen(const char *__restrict, const char *__restrict, FILE *__restrict);
int fclose(FILE *);

int remove(const char *);
int rename(const char *, const char *);

int feof(FILE *);
int ferror(FILE *);
int fflush(FILE *);
void clearerr(FILE *);

int fseek(FILE *, long, int);
long ftell(FILE *);
void rewind(FILE *);

int fgetpos(FILE *__restrict, fpos_t *__restrict);
int fsetpos(FILE *, const fpos_t *);

size_t fread(void *__restrict, size_t, size_t, FILE *__restrict);
size_t fwrite(const void *__restrict, size_t, size_t, FILE *__restrict);

int fgetc(FILE *);
int getc(FILE *);
int getchar(void);
int ungetc(int, FILE *);

int fputc(int, FILE *);
int putc(int, FILE *);
int putchar(int);

char *fgets(char *__restrict, int, FILE *__restrict);
#if __STDC_VERSION__ < 201112L
char *gets(char *);
#endif

int fputs(const char *__restrict, FILE *__restrict);
int puts(const char *);

int printf(const char *__restrict, ...);
int fprintf(FILE *__restrict, const char *__restrict, ...);
int sprintf(char *__restrict, const char *__restrict, ...);
int snprintf(char *__restrict, size_t, const char *__restrict, ...);

int vprintf(const char *__restrict, __isoc_va_list);
int vfprintf(FILE *__restrict, const char *__restrict, __isoc_va_list);
int vsprintf(char *__restrict, const char *__restrict, __isoc_va_list);
int vsnprintf(char *__restrict, size_t, const char *__restrict, __isoc_va_list);

int scanf(const char *__restrict, ...);
int fscanf(FILE *__restrict, const char *__restrict, ...);
int sscanf(const char *__restrict, const char *__restrict, ...);
int vscanf(const char *__restrict, __isoc_va_list);
int vfscanf(FILE *__restrict, const char *__restrict, __isoc_va_list);
int vsscanf(const char *__restrict, const char *__restrict, __isoc_va_list);

void perror(const char *);

int setvbuf(FILE *__restrict, char *__restrict, int, size_t);
void setbuf(FILE *__restrict, char *__restrict);

char *tmpnam(char *);
FILE *tmpfile(void);

#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)
FILE *fmemopen(void *__restrict, size_t, const char *__restrict);
FILE *open_memstream(char **, size_t *);
FILE *fdopen(int, const char *);
FILE *popen(const char *, const char *);
int pclose(FILE *);
int fileno(FILE *);
int fseeko(FILE *, off_t, int);
off_t ftello(FILE *);
int dprintf(int, const char *__restrict, ...);
int vdprintf(int, const char *__restrict, __isoc_va_list);
void flockfile(FILE *);
int ftrylockfile(FILE *);
void funlockfile(FILE *);
int getc_unlocked(FILE *);
int getchar_unlocked(void);
int putc_unlocked(int, FILE *);
int putchar_unlocked(int);
ssize_t getdelim(char **__restrict, size_t *__restrict, int, FILE *__restrict);
ssize_t getline(char **__restrict, size_t *__restrict, FILE *__restrict);
int renameat(int, const char *, int, const char *);
char *ctermid(char *);
#define L_ctermid 20
#endif

#if defined(_GNU_SOURCE)
#define RENAME_NOREPLACE (1 << 0)
#define RENAME_EXCHANGE  (1 << 1)
#define RENAME_WHITEOUT  (1 << 2)

int renameat2(int, const char *, int, const char *, unsigned);
#endif

#if defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)
#define P_tmpdir "/tmp"
char *tempnam(const char *, const char *);
#endif

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define L_cuserid 20
char *cuserid(char *);
void setlinebuf(FILE *);
void setbuffer(FILE *, char *, size_t);
int fgetc_unlocked(FILE *);
int fputc_unlocked(int, FILE *);
int fflush_unlocked(FILE *);
size_t fread_unlocked(void *, size_t, size_t, FILE *);
size_t fwrite_unlocked(const void *, size_t, size_t, FILE *);
void clearerr_unlocked(FILE *);
int feof_unlocked(FILE *);
int ferror_unlocked(FILE *);
int fileno_unlocked(FILE *);
int getw(FILE *);
int putw(int, FILE *);
char *fgetln(FILE *, size_t *);
int asprintf(char **, const char *, ...);
int vasprintf(char **, const char *, __isoc_va_list);
#endif

#ifdef _GNU_SOURCE
char *fgets_unlocked(char *, int, FILE *);
int fputs_unlocked(const char *, FILE *);

typedef ssize_t (cookie_read_function_t)(void *, char *, size_t);
typedef ssize_t (cookie_write_function_t)(void *, const char *, size_t);
typedef int (cookie_seek_function_t)(void *, off_t *, int);
typedef int (cookie_close_function_t)(void *);

typedef struct _IO_cookie_io_functions_t {
	cookie_read_function_t *read;
	cookie_write_function_t *write;
	cookie_seek_function_t *seek;
	cookie_close_function_t *close;
} cookie_io_functions_t;

FILE *fopencookie(void *, const char *, cookie_io_functions_t);
struct obstack;
int obstack_printf(struct obstack *__restrict, const char *__restrict, ...);
int obstack_vprintf(struct obstack *__restrict, const char *__restrict, __isoc_va_list);
#endif

#if defined(_LARGEFILE_SOURCE) \
 && !defined(_POSIX_SOURCE) && !defined(_POSIX_C_SOURCE) \
 && !defined(_XOPEN_SOURCE) && !defined(_GNU_SOURCE) \
 && !defined(_BSD_SOURCE)
int fseeko(FILE *, off_t, int);
off_t ftello(FILE *);
#endif

#if defined(_LARGEFILE64_SOURCE)
#define fpos64_t fpos_t
#define off64_t off_t
FILE *fopen64(const char *__restrict, const char *__restrict);
FILE *freopen64(const char *__restrict, const char *__restrict, FILE *__restrict);
FILE *tmpfile64(void);
int fseeko64(FILE *, off64_t, int);
off64_t ftello64(FILE *);
int fgetpos64(FILE *__restrict, fpos64_t *__restrict);
int fsetpos64(FILE *, const fpos64_t *);
#endif

#ifdef __FORTIFY_LEVEL
int __sprintf_chk(char *__restrict, int, size_t, const char *__restrict, ...);
int __vsprintf_chk(char *__restrict, int, size_t, const char *__restrict, __isoc_va_list);
int __snprintf_chk(char *__restrict, size_t, int, size_t, const char *__restrict, ...);
int __vsnprintf_chk(char *__restrict, size_t, int, size_t, const char *__restrict, __isoc_va_list);
char *__fgets_chk(char *__restrict, size_t, int, FILE *__restrict);
size_t __fread_chk(void *__restrict, size_t, size_t, size_t, FILE *__restrict);

int __fortify_sprintf(char *__restrict, const char *__restrict, ...) __asm__("sprintf");
int __fortify_vsprintf(char *__restrict, const char *__restrict, __isoc_va_list) __asm__("vsprintf");
int __fortify_snprintf(char *__restrict, size_t, const char *__restrict, ...) __asm__("snprintf");
int __fortify_vsnprintf(char *__restrict, size_t, const char *__restrict, __isoc_va_list) __asm__("vsnprintf");
char *__fortify_fgets(char *__restrict, int, FILE *__restrict) __asm__("fgets");
size_t __fortify_fread(void *__restrict, size_t, size_t, FILE *__restrict) __asm__("fread");

__fortify_inline int vsprintf(char *__restrict const __s __fortify_pos1, const char *__restrict __fmt, __isoc_va_list __ap)
{
	size_t __sz = __bos(__s);
#if __FORTIFY_LEVEL < 2
	if (__sz == (size_t)-1)
		return __fortify_vsprintf(__s, __fmt, __ap);
#endif
	return __vsprintf_chk(__s, __FORTIFY_LEVEL - 1, __sz, __fmt, __ap);
}

__fortify_inline int vsnprintf(char *__restrict const __s __fortify_pos1, size_t __n, const char *__restrict __fmt, __isoc_va_list __ap)
{
	size_t __sz = __bos(__s);
#if __FORTIFY_LEVEL < 2
	if (__sz == (size_t)-1 || (__builtin_constant_p(__n) && __n <= __sz))
		return __fortify_vsnprintf(__s, __n, __fmt, __ap);
#endif
	return __vsnprintf_chk(__s, __n, __FORTIFY_LEVEL - 1, __sz, __fmt, __ap);
}

__fortify_inline int sprintf(char *__restrict const __s __fortify_pos1, const char *__restrict __fmt, ...)
{
	size_t __sz = __bos(__s);
#ifdef __clang__
	__builtin_va_list __ap;
	int __r;
	__builtin_va_start(__ap, __fmt);
#if __FORTIFY_LEVEL < 2
	if (__sz == (size_t)-1)
		__r = __fortify_vsprintf(__s, __fmt, __ap);
	else
#endif
		__r = __vsprintf_chk(__s, __FORTIFY_LEVEL - 1, __sz, __fmt, __ap);
	__builtin_va_end(__ap);
	return __r;
#else
#if __FORTIFY_LEVEL < 2
	if (__sz == (size_t)-1)
		return __fortify_sprintf(__s, __fmt, __builtin_va_arg_pack());
#endif
	return __sprintf_chk(__s, __FORTIFY_LEVEL - 1, __sz, __fmt, __builtin_va_arg_pack());
#endif
}

__fortify_inline int snprintf(char *__restrict const __s __fortify_pos1, size_t __n, const char *__restrict __fmt, ...)
{
	size_t __sz = __bos(__s);
#ifdef __clang__
	__builtin_va_list __ap;
	int __r;
	__builtin_va_start(__ap, __fmt);
#if __FORTIFY_LEVEL < 2
	if (__sz == (size_t)-1 || (__builtin_constant_p(__n) && __n <= __sz))
		__r = __fortify_vsnprintf(__s, __n, __fmt, __ap);
	else
#endif
		__r = __vsnprintf_chk(__s, __n, __FORTIFY_LEVEL - 1, __sz, __fmt, __ap);
	__builtin_va_end(__ap);
	return __r;
#else
#if __FORTIFY_LEVEL < 2
	if (__sz == (size_t)-1 || (__builtin_constant_p(__n) && __n <= __sz))
		return __fortify_snprintf(__s, __n, __fmt, __builtin_va_arg_pack());
#endif
	return __snprintf_chk(__s, __n, __FORTIFY_LEVEL - 1, __sz, __fmt, __builtin_va_arg_pack());
#endif
}

__fortify_inline char *fgets(char *__restrict const __s __fortify_pos1, int __n, FILE *__restrict __fp)
{
	size_t __sz = __bos(__s);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n < 0 || (size_t)__n > __sz))
		return __fgets_chk(__s, __sz, __n, __fp);
	return __fortify_fgets(__s, __n, __fp);
}

__fortify_inline size_t fread(void *__restrict const __p __fortify_pos0, size_t __size, size_t __n, FILE *__restrict __fp)
{
	size_t __sz = __bos0(__p);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__size) || !__builtin_constant_p(__n) || (__n != 0 && __size > __sz / __n)))
		return __fread_chk(__p, __sz, __size, __n, __fp);
	return __fortify_fread(__p, __size, __n, __fp);
}

#if __STDC_VERSION__ < 201112L
char *__gets_chk(char *, size_t);
char *__fortify_gets(char *) __asm__("gets");

__fortify_inline char *gets(char *const __s __fortify_pos1)
{
	size_t __sz = __bos(__s);
	if (__sz != (size_t)-1)
		return __gets_chk(__s, __sz);
	return __fortify_gets(__s);
}
#endif

#if __FORTIFY_LEVEL >= 2
int __printf_chk(int, const char *__restrict, ...);
int __fprintf_chk(FILE *__restrict, int, const char *__restrict, ...);
int __vprintf_chk(int, const char *__restrict, __isoc_va_list);
int __vfprintf_chk(FILE *__restrict, int, const char *__restrict, __isoc_va_list);

__fortify_gnu_inline int vprintf(const char *__restrict __fmt, __isoc_va_list __ap)
{
	return __vprintf_chk(__FORTIFY_LEVEL - 1, __fmt, __ap);
}

__fortify_gnu_inline int vfprintf(FILE *__restrict __fp, const char *__restrict __fmt, __isoc_va_list __ap)
{
	return __vfprintf_chk(__fp, __FORTIFY_LEVEL - 1, __fmt, __ap);
}

__fortify_gnu_inline int printf(const char *__restrict __fmt, ...)
{
#ifdef __clang__
	__builtin_va_list __ap;
	int __r;
	__builtin_va_start(__ap, __fmt);
	__r = __vprintf_chk(__FORTIFY_LEVEL - 1, __fmt, __ap);
	__builtin_va_end(__ap);
	return __r;
#else
	return __printf_chk(__FORTIFY_LEVEL - 1, __fmt, __builtin_va_arg_pack());
#endif
}

__fortify_gnu_inline int fprintf(FILE *__restrict __fp, const char *__restrict __fmt, ...)
{
#ifdef __clang__
	__builtin_va_list __ap;
	int __r;
	__builtin_va_start(__ap, __fmt);
	__r = __vfprintf_chk(__fp, __FORTIFY_LEVEL - 1, __fmt, __ap);
	__builtin_va_end(__ap);
	return __r;
#else
	return __fprintf_chk(__fp, __FORTIFY_LEVEL - 1, __fmt, __builtin_va_arg_pack());
#endif
}

#if defined(_POSIX_SOURCE) || defined(_POSIX_C_SOURCE) \
 || defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) \
 || defined(_BSD_SOURCE)
int __dprintf_chk(int, int, const char *__restrict, ...);
int __vdprintf_chk(int, int, const char *__restrict, __isoc_va_list);

__fortify_gnu_inline int vdprintf(int __fd, const char *__restrict __fmt, __isoc_va_list __ap)
{
	return __vdprintf_chk(__fd, __FORTIFY_LEVEL - 1, __fmt, __ap);
}

__fortify_gnu_inline int dprintf(int __fd, const char *__restrict __fmt, ...)
{
#ifdef __clang__
	__builtin_va_list __ap;
	int __r;
	__builtin_va_start(__ap, __fmt);
	__r = __vdprintf_chk(__fd, __FORTIFY_LEVEL - 1, __fmt, __ap);
	__builtin_va_end(__ap);
	return __r;
#else
	return __dprintf_chk(__fd, __FORTIFY_LEVEL - 1, __fmt, __builtin_va_arg_pack());
#endif
}
#endif
#endif

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
size_t __fread_unlocked_chk(void *__restrict, size_t, size_t, size_t, FILE *__restrict);
size_t __fortify_fread_unlocked(void *__restrict, size_t, size_t, FILE *__restrict) __asm__("fread_unlocked");

__fortify_inline size_t fread_unlocked(void *__restrict const __p __fortify_pos0, size_t __size, size_t __n, FILE *__restrict __fp)
{
	size_t __sz = __bos0(__p);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__size) || !__builtin_constant_p(__n) || (__n != 0 && __size > __sz / __n)))
		return __fread_unlocked_chk(__p, __sz, __size, __n, __fp);
	return __fortify_fread_unlocked(__p, __size, __n, __fp);
}

#if __FORTIFY_LEVEL >= 2
int __asprintf_chk(char **__restrict, int, const char *__restrict, ...);
int __vasprintf_chk(char **__restrict, int, const char *__restrict, __isoc_va_list);

__fortify_gnu_inline int vasprintf(char **__p, const char *__fmt, __isoc_va_list __ap)
{
	return __vasprintf_chk(__p, __FORTIFY_LEVEL - 1, __fmt, __ap);
}

__fortify_gnu_inline int asprintf(char **__p, const char *__fmt, ...)
{
#ifdef __clang__
	__builtin_va_list __ap;
	int __r;
	__builtin_va_start(__ap, __fmt);
	__r = __vasprintf_chk(__p, __FORTIFY_LEVEL - 1, __fmt, __ap);
	__builtin_va_end(__ap);
	return __r;
#else
	return __asprintf_chk(__p, __FORTIFY_LEVEL - 1, __fmt, __builtin_va_arg_pack());
#endif
}
#endif
#endif

#ifdef _GNU_SOURCE
char *__fgets_unlocked_chk(char *__restrict, size_t, int, FILE *__restrict);
char *__fortify_fgets_unlocked(char *__restrict, int, FILE *__restrict) __asm__("fgets_unlocked");

__fortify_inline char *fgets_unlocked(char *__restrict const __s __fortify_pos1, int __n, FILE *__restrict __fp)
{
	size_t __sz = __bos(__s);
	if (__sz != (size_t)-1 && (!__builtin_constant_p(__n) || __n < 0 || (size_t)__n > __sz))
		return __fgets_unlocked_chk(__s, __sz, __n, __fp);
	return __fortify_fgets_unlocked(__s, __n, __fp);
}
#endif
#endif

#if defined(_ISOC23_SOURCE) || defined(_ISOC2X_SOURCE) \
	|| (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L)
int __isoc23_scanf(const char *__restrict, ...);
int __isoc23_fscanf(FILE *__restrict, const char *__restrict, ...);
int __isoc23_sscanf(const char *__restrict, const char *__restrict, ...);
int __isoc23_vscanf(const char *__restrict, __isoc_va_list);
int __isoc23_vfscanf(FILE *__restrict, const char *__restrict, __isoc_va_list);
int __isoc23_vsscanf(const char *__restrict, const char *__restrict, __isoc_va_list);
__REDIR(scanf, __isoc23_scanf);
__REDIR(fscanf, __isoc23_fscanf);
__REDIR(sscanf, __isoc23_sscanf);
__REDIR(vscanf, __isoc23_vscanf);
__REDIR(vfscanf, __isoc23_vfscanf);
__REDIR(vsscanf, __isoc23_vsscanf);
#endif

#ifdef __cplusplus
}
#endif

#endif
