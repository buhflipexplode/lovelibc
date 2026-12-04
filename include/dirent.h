#ifndef	_DIRENT_H
#define	_DIRENT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_ino_t
#define __NEED_off_t
#define __NEED_reclen_t
#define __NEED_size_t
#define __NEED_ssize_t

#include <bits/alltypes.h>

#include <bits/dirent.h>

struct posix_dent {
	ino_t d_ino;
	off_t d_off;
	reclen_t d_reclen;
	unsigned char d_type;
	char d_name[];
};

typedef struct __dirstream DIR;

#define d_fileno d_ino

int            closedir(DIR *);
DIR           *fdopendir(int);
DIR           *opendir(const char *);
struct dirent *readdir(DIR *);
int            readdir_r(DIR *__restrict, struct dirent *__restrict, struct dirent **__restrict);
void           rewinddir(DIR *);
int            dirfd(DIR *);

ssize_t posix_getdents(int, void *, size_t, int);

int alphasort(const struct dirent **, const struct dirent **);
int scandir(const char *, struct dirent ***, int (*)(const struct dirent *), int (*)(const struct dirent **, const struct dirent **));

#if defined(_XOPEN_SOURCE) || defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
void           seekdir(DIR *, long);
long           telldir(DIR *);
#endif

#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12
#define DT_WHT 14

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define IFTODT(x) ((x)>>12 & 017)
#define DTTOIF(x) ((x)<<12)
int getdents(int, struct dirent *, size_t);
#endif

#ifdef _GNU_SOURCE
int versionsort(const struct dirent **, const struct dirent **);
int scandirat(int, const char *__restrict, struct dirent ***__restrict, int (*)(const struct dirent *), int (*)(const struct dirent **, const struct dirent **));
#endif

#if defined(_LARGEFILE64_SOURCE)
#define dirent64 dirent
#define off64_t off_t
#define ino64_t ino_t
struct dirent64 *readdir64(DIR *);
int readdir64_r(DIR *__restrict, struct dirent64 *__restrict, struct dirent64 **__restrict);
int scandir64(const char *__restrict, struct dirent64 ***__restrict, int (*)(const struct dirent64 *), int (*)(const struct dirent64 **, const struct dirent64 **));
int alphasort64(const struct dirent64 **, const struct dirent64 **);
#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
ssize_t getdirentries64(int, char *__restrict, size_t, off64_t *__restrict);
#endif
#ifdef _GNU_SOURCE
int scandirat64(int, const char *__restrict, struct dirent64 ***__restrict, int (*)(const struct dirent64 *), int (*)(const struct dirent64 **, const struct dirent64 **));
int versionsort64(const struct dirent64 **, const struct dirent64 **);
#endif
#endif

#if defined(_GNU_SOURCE) || defined(_LARGEFILE64_SOURCE)
ssize_t getdents64(int, void *, size_t);
#endif

#ifdef __cplusplus
}
#endif

#endif
