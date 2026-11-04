#ifndef _FTS_H
#define _FTS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>

#define FTS_COMFOLLOW         0x0001
#define FTS_LOGICAL           0x0002
#define FTS_NOCHDIR           0x0004
#define FTS_NOSTAT            0x0008
#define FTS_PHYSICAL          0x0010
#define FTS_SEEDOT            0x0020
#define FTS_XDEV              0x0040
#define FTS_WHITEOUT          0x0080
#define FTS_NAMEONLY          0x0100
#define FTS_STOP              0x0200
#define FTS_TIGHT_CYCLE_CHECK 0x0400
#define FTS_CWDFD             0x0800
#define FTS_DEFER_STAT        0x1000
#define FTS_VERBATIM          0x2000
#define FTS_MOUNT             0x4000
#define FTS_OPTIONMASK        0x7fff

#define FTS_ROOTPARENTLEVEL (-1)
#define FTS_ROOTLEVEL         0

#define FTS_D       1
#define FTS_DC      2
#define FTS_DEFAULT 3
#define FTS_DNR     4
#define FTS_DOT     5
#define FTS_DP      6
#define FTS_ERR     7
#define FTS_F       8
#define FTS_INIT    9
#define FTS_NS      10
#define FTS_NSOK    11
#define FTS_SL      12
#define FTS_SLNONE  13
#define FTS_W       14

#define FTS_DONTCHDIR 0x01
#define FTS_SYMFOLLOW 0x02
#define FTS_FOLLOWED  0x04

#define FTS_AGAIN   1
#define FTS_FOLLOW  2
#define FTS_NOINSTR 3
#define FTS_SKIP    4

typedef struct _ftsent {
	struct _ftsent *fts_cycle;
	struct _ftsent *fts_parent;
	struct _ftsent *fts_link;
	long fts_number;
	void *fts_pointer;
	char *fts_accpath;
	char *fts_path;
	int fts_errno;
	int fts_symfd;
	unsigned short fts_pathlen;
	unsigned short fts_namelen;
	ino_t fts_ino;
	dev_t fts_dev;
	nlink_t fts_nlink;
	short fts_level;
	unsigned short fts_info;
	unsigned short fts_flags;
	unsigned short fts_instr;
	struct stat *fts_statp;
	char fts_name[1];
} FTSENT;

typedef struct {
	struct _ftsent *fts_cur;
	struct _ftsent *fts_child;
	struct _ftsent **fts_array;
	dev_t fts_dev;
	char *fts_path;
	int fts_rfd;
	int fts_pathlen;
	int fts_nitems;
	int (*fts_compar)(const struct _ftsent **, const struct _ftsent **);
	int fts_options;
	int fts_cwd_fd;
	void *fts_cycle_ht;
	size_t fts_cycle_cap;
	size_t fts_cycle_cnt;
} FTS;

FTSENT *fts_children(FTS *, int);
int fts_close(FTS *);
FTS *fts_open(char *const *, int, int (*)(const FTSENT **, const FTSENT **));
FTSENT *fts_read(FTS *);
int fts_set(FTS *, FTSENT *, int);

#ifdef _LARGEFILE64_SOURCE
typedef FTS FTS64;
typedef FTSENT FTSENT64;

FTSENT64 *fts64_children(FTS64 *, int);
int fts64_close(FTS64 *);
FTS64 *fts64_open(char *const *, int, int (*)(const FTSENT64 **, const FTSENT64 **));
FTSENT64 *fts64_read(FTS64 *);
int fts64_set(FTS64 *, FTSENT64 *, int);
#endif

#ifdef __cplusplus
}
#endif

#endif
