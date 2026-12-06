#ifndef	_GLOB_H
#define	_GLOB_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_size_t

#include <bits/alltypes.h>

#if defined(_BSD_SOURCE) || defined(_GNU_SOURCE) || defined(_LARGEFILE64_SOURCE)
struct dirent;
struct stat;
#endif

typedef struct {
	size_t gl_pathc;
	char **gl_pathv;
	size_t gl_offs;
#if defined(_BSD_SOURCE) || defined(_GNU_SOURCE) || defined(_LARGEFILE64_SOURCE)
	int gl_flags;
	void (*gl_closedir)(void *);
	struct dirent *(*gl_readdir)(void *);
	void *(*gl_opendir)(const char *);
	int (*gl_lstat)(const char *__restrict, struct stat *__restrict);
	int (*gl_stat)(const char *__restrict, struct stat *__restrict);
#else
	int __dummy1;
	void *__dummy2[5];
#endif
} glob_t;

int  glob(const char *__restrict, int, int (*)(const char *, int), glob_t *__restrict);
void globfree(glob_t *);
#ifdef _GNU_SOURCE
int  glob_pattern_p(const char *, int);
#endif

#define GLOB_ERR      0x01
#define GLOB_MARK     0x02
#define GLOB_NOSORT   0x04
#define GLOB_DOOFFS   0x08
#define GLOB_NOCHECK  0x10
#define GLOB_APPEND   0x20
#define GLOB_NOESCAPE 0x40
#define	GLOB_PERIOD   0x80

#if defined(_BSD_SOURCE) || defined(_GNU_SOURCE) || defined(_LARGEFILE64_SOURCE)
#define GLOB_MAGCHAR    0x100
#define GLOB_ALTDIRFUNC 0x200
#define GLOB_BRACE      0x0400
#define GLOB_NOMAGIC    0x0800
#define GLOB_ONLYDIR    0x2000
#endif

#define GLOB_TILDE       0x1000
#define GLOB_TILDE_CHECK 0x4000

#define GLOB_NOSPACE 1
#define GLOB_ABORTED 2
#define GLOB_NOMATCH 3
#define GLOB_NOSYS   4

#if defined(_LARGEFILE64_SOURCE)
#ifndef dirent64
#define dirent64 dirent
#endif
#ifndef stat64
#define stat64 stat
#endif
#define glob64_t glob_t
int  glob64(const char *__restrict, int, int (*)(const char *, int), glob64_t *__restrict);
void globfree64(glob64_t *);
#endif

#ifdef __cplusplus
}
#endif

#endif
