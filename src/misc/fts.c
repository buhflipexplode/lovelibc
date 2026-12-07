#define _GNU_SOURCE
#include <fts.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * File hierarchy traversal (fts) invariants:
 *
 * 1. FTSENT tree & sibling list layout:
 *    - fts_open() allocates a synthetic sentinel node at FTS_ROOTPARENTLEVEL
 *      (-1) with fts_info == FTS_INIT; its fts_link points to the sibling list
 *      of root paths (level FTS_ROOTLEVEL == 0).
 *    - Each visited directory keeps its FTSENT live on the fts_parent chain
 *      until post-order (FTS_DP) completion. Siblings within a directory are
 *      chained via fts_link and freed as fts_read() advances past them.
 *    - Every FTSENT embeds fts_name[], an aligned struct stat, and (for root
 *      entries) a copy of the initial path string in a single allocation.
 *
 * 2. Working directory strategies:
 *    - Default chdir mode: sp->fts_rfd holds an open fd to the starting cwd.
 *      Descending fchdir()s into each directory so fts_accpath is the bare
 *      fts_name; ascending uses chdir(".."), fchdir(fts_symfd) when returning
 *      across a followed symlink, or fchdir(sp->fts_rfd) at root level.
 *    - FTS_CWDFD mode: process cwd is never mutated. sp->fts_cwd_fd holds the
 *      active directory fd for openat()/fstatat(), and parent fds are saved as
 *      a stack in ancestor fts_symfd slots.
 *    - FTS_NOCHDIR mode (implied by FTS_LOGICAL): all relative lookups resolve
 *      from AT_FDCWD via the full path in sp->fts_path.
 *
 * 3. Directory cycle detection:
 *    - Plain physical walks only need an ancestor-chain scan because hardlinked
 *      directories do not occur on POSIX filesystems.
 *    - Under FTS_LOGICAL or FTS_TIGHT_CYCLE_CHECK (symlink loops or bind-mount
 *      cycles), active (dev, ino) pairs are indexed in sp->fts_cycle_ht, an
 *      open-addressed power-of-two table using backward-shift deletion so
 *      removals on FTS_DP never accumulate tombstones.
 */

enum fts_build_mode {
	FTS_BUILD_CHILD = 1, /* fts_read() descending into current directory */
	FTS_BUILD_NAMES = 2, /* fts_children(..., FTS_NAMEONLY) */
	FTS_BUILD_READ  = 3  /* fts_children(..., 0) */
};

enum {
	FTS_MIN_ROOT_PATH  = 1024,
	FTS_PATH_GROW_PAD  = 256,
	FTS_INIT_CYCLE_CAP = 64,
	FTS_MIN_DUP_FD     = 3
};

#define ISDOT(a) ((a)[0] == '.' && (!(a)[1] || ((a)[1] == '.' && !(a)[2])))

struct fts_cmp_ctx {
	int (*compar)(const FTSENT **, const FTSENT **);
};

static int cmp_trampoline(const void *a, const void *b, void *arg)
{
	const struct fts_cmp_ctx *ctx = arg;
	return ctx->compar((const FTSENT **)a, (const FTSENT **)b);
}

static size_t stat_align_off(size_t namelen)
{
	size_t raw = offsetof(FTSENT, fts_name) + namelen + 1;
	size_t al = sizeof(struct { char c; struct stat s; }) - sizeof(struct stat);
	if (al < sizeof(void *))
		al = sizeof(void *);
	return (raw + al - 1) & ~(al - 1);
}

static FTSENT *fts_alloc_full(FTS *sp, const char *name, size_t namelen,
                              const char *fullpath, size_t fulllen)
{
	size_t off = stat_align_off(namelen);
	size_t extra = fullpath ? (fulllen + 1) : 0;
	FTSENT *p = calloc(1, off + sizeof(struct stat) + extra);
	if (!p)
		return 0;

	p->fts_statp = (struct stat *)((char *)p + off);
	p->fts_namelen = (unsigned short)namelen;
	if (namelen)
		memcpy(p->fts_name, name, namelen);
	p->fts_name[namelen] = '\0';

	if (fullpath) {
		char *rf = (char *)p->fts_statp + sizeof(struct stat);
		memcpy(rf, fullpath, fulllen);
		rf[fulllen] = '\0';
		p->fts_path = rf;
		p->fts_accpath = rf;
		p->fts_pathlen = (unsigned short)fulllen;
	} else {
		p->fts_path = sp->fts_path;
	}
	p->fts_symfd = -1;
	return p;
}

static FTSENT *fts_alloc(FTS *sp, const char *name, size_t namelen)
{
	return fts_alloc_full(sp, name, namelen, 0, 0);
}

static void fts_lfree(FTSENT *head)
{
	while (head) {
		FTSENT *next = head->fts_link;
		if (head->fts_symfd >= 0 && head->fts_symfd != AT_FDCWD)
			close(head->fts_symfd);
		free(head);
		head = next;
	}
}

static int fts_palloc(FTS *sp, size_t needed)
{
	size_t curcap = (size_t)sp->fts_pathlen;
	if (needed <= curcap)
		return 0;
	size_t newcap = curcap + needed + FTS_PATH_GROW_PAD;
	if (newcap < curcap) {
		errno = ENAMETOOLONG;
		return -1;
	}
	char *np = realloc(sp->fts_path, newcap);
	if (!np)
		return -1;
	sp->fts_path = np;
	sp->fts_pathlen = (int)newcap;
	return 0;
}

static void fts_load(FTS *sp, FTSENT *p)
{
	size_t len = p->fts_pathlen;
	memcpy(sp->fts_path, p->fts_accpath, len + 1);
	p->fts_path = sp->fts_path;
}

/* --- Active directory cycle detection --- */

static uint64_t cycle_hash(dev_t dev, ino_t ino)
{
	uint64_t h = ((uint64_t)dev * 0x9e3779b97f4a7c15ULL) ^ (uint64_t)ino;
	h ^= h >> 30;
	h *= 0xbf58476d1ce4e5b9ULL;
	h ^= h >> 27;
	return h;
}

static int cycle_rehash(FTS *sp, size_t new_cap)
{
	FTSENT **nt = calloc(new_cap, sizeof(FTSENT *));
	if (!nt)
		return -1;

	FTSENT **ot = sp->fts_cycle_ht;
	size_t ocap = sp->fts_cycle_cap;
	size_t mask = new_cap - 1;
	for (size_t i = 0; i < ocap; i++) {
		FTSENT *e = ot[i];
		if (!e)
			continue;
		size_t idx = (size_t)cycle_hash(e->fts_dev, e->fts_ino) & mask;
		while (nt[idx])
			idx = (idx + 1) & mask;
		nt[idx] = e;
	}
	free(ot);
	sp->fts_cycle_ht = nt;
	sp->fts_cycle_cap = new_cap;
	return 0;
}

static FTSENT *cycle_find(FTS *sp, FTSENT *p)
{
	if (sp->fts_cycle_ht && sp->fts_cycle_cap) {
		FTSENT **ht = sp->fts_cycle_ht;
		size_t cap = sp->fts_cycle_cap;
		size_t mask = cap - 1;
		size_t idx = (size_t)cycle_hash(p->fts_dev, p->fts_ino) & mask;
		for (size_t step = 0; step < cap; step++) {
			FTSENT *e = ht[idx];
			if (!e)
				return 0;
			if (e->fts_dev == p->fts_dev && e->fts_ino == p->fts_ino)
				return e;
			idx = (idx + 1) & mask;
		}
		return 0;
	}
	for (FTSENT *a = p->fts_parent; a && a->fts_level >= FTS_ROOTLEVEL; a = a->fts_parent) {
		if (a->fts_dev == p->fts_dev && a->fts_ino == p->fts_ino)
			return a;
	}
	return 0;
}

static int cycle_insert(FTS *sp, FTSENT *p)
{
	if (!(sp->fts_options & (FTS_TIGHT_CYCLE_CHECK | FTS_LOGICAL)))
		return 0;
	if (!sp->fts_cycle_ht || (sp->fts_cycle_cnt + 1) * 2 >= sp->fts_cycle_cap) {
		size_t ncap = sp->fts_cycle_cap ? sp->fts_cycle_cap * 2 : FTS_INIT_CYCLE_CAP;
		if (cycle_rehash(sp, ncap) < 0)
			return -1;
	}
	FTSENT **ht = sp->fts_cycle_ht;
	size_t cap = sp->fts_cycle_cap;
	size_t mask = cap - 1;
	size_t idx = (size_t)cycle_hash(p->fts_dev, p->fts_ino) & mask;
	for (size_t step = 0; step < cap; step++) {
		FTSENT *e = ht[idx];
		if (!e) {
			ht[idx] = p;
			sp->fts_cycle_cnt++;
			return 0;
		}
		if (e == p)
			return 0;
		idx = (idx + 1) & mask;
	}
	return -1;
}

/*
 * Backward-shift deletion preserves linear-probing probe chains without
 * leaving tombstone markers behind across deep directory traversals.
 */
static void cycle_remove(FTS *sp, FTSENT *p)
{
	if (!sp->fts_cycle_ht || !sp->fts_cycle_cap)
		return;
	FTSENT **ht = sp->fts_cycle_ht;
	size_t cap = sp->fts_cycle_cap;
	size_t mask = cap - 1;
	size_t idx = (size_t)cycle_hash(p->fts_dev, p->fts_ino) & mask;
	for (size_t step = 0; step < cap; step++) {
		FTSENT *e = ht[idx];
		if (!e)
			return;
		if (e == p) {
			size_t hole = idx;
			size_t cur = (hole + 1) & mask;
			while (ht[cur]) {
				size_t home = (size_t)cycle_hash(ht[cur]->fts_dev, ht[cur]->fts_ino) & mask;
				if (((hole - home) & mask) < ((cur - home) & mask)) {
					ht[hole] = ht[cur];
					hole = cur;
				}
				cur = (cur + 1) & mask;
			}
			ht[hole] = 0;
			if (sp->fts_cycle_cnt)
				sp->fts_cycle_cnt--;
			return;
		}
		idx = (idx + 1) & mask;
	}
}

static int fts_check_dir_cycle(FTS *sp, FTSENT *p)
{
	if (p->fts_info != FTS_D)
		return 0;
	FTSENT *anc = cycle_find(sp, p);
	if (anc) {
		p->fts_cycle = anc;
		p->fts_info = FTS_DC;
		return 0;
	}
	if (cycle_insert(sp, p) < 0) {
		sp->fts_options |= FTS_STOP;
		errno = ENOMEM;
		return -1;
	}
	return 0;
}

/* --- Stat, sorting, and working-directory transitions --- */

static int fts_base_dfd(const FTS *sp)
{
	return (sp->fts_options & FTS_CWDFD) ? sp->fts_cwd_fd : AT_FDCWD;
}

static unsigned short fts_stat_at(FTS *sp, int dir_fd, const char *path,
                                  FTSENT *p, int follow)
{
	struct stat *sbp = p->fts_statp;

	if (p->fts_level == FTS_ROOTLEVEL && (sp->fts_options & FTS_COMFOLLOW))
		follow = 1;

	if ((sp->fts_options & FTS_LOGICAL) || follow) {
		if (fstatat(dir_fd, path, sbp, 0) < 0) {
			int saved_errno = errno;
			if (fstatat(dir_fd, path, sbp, AT_SYMLINK_NOFOLLOW) == 0 &&
			    S_ISLNK(sbp->st_mode)) {
				p->fts_errno = (saved_errno == ENOENT) ? 0 : saved_errno;
				p->fts_ino = sbp->st_ino;
				p->fts_dev = sbp->st_dev;
				p->fts_nlink = sbp->st_nlink;
				return FTS_SLNONE;
			}
			p->fts_errno = saved_errno;
			memset(sbp, 0, sizeof *sbp);
			return FTS_NS;
		}
	} else if (fstatat(dir_fd, path, sbp, AT_SYMLINK_NOFOLLOW) < 0) {
		p->fts_errno = errno;
		memset(sbp, 0, sizeof *sbp);
		return FTS_NS;
	}

	p->fts_errno = 0;
	p->fts_ino = sbp->st_ino;
	p->fts_dev = sbp->st_dev;
	p->fts_nlink = sbp->st_nlink;

	if (S_ISDIR(sbp->st_mode))
		return (p->fts_level != FTS_ROOTLEVEL && ISDOT(p->fts_name)) ? FTS_DOT : FTS_D;
	if (S_ISLNK(sbp->st_mode))
		return FTS_SL;
	if (S_ISREG(sbp->st_mode))
		return FTS_F;
	return FTS_DEFAULT;
}

static unsigned short fts_stat(FTS *sp, FTSENT *p, int follow)
{
	return fts_stat_at(sp, fts_base_dfd(sp), p->fts_accpath, p, follow);
}

static FTSENT *fts_sort(FTS *sp, FTSENT *head, size_t nitems)
{
	if (nitems > (size_t)sp->fts_nitems) {
		FTSENT **na = realloc(sp->fts_array, nitems * sizeof(FTSENT *));
		if (!na)
			return head;
		sp->fts_array = na;
		sp->fts_nitems = (int)nitems;
	}
	FTSENT *p = head;
	for (size_t i = 0; i < nitems; i++) {
		sp->fts_array[i] = p;
		p = p->fts_link;
	}
	struct fts_cmp_ctx ctx = { sp->fts_compar };
	qsort_r(sp->fts_array, nitems, sizeof(FTSENT *), cmp_trampoline, &ctx);
	for (size_t i = 0; i + 1 < nitems; i++)
		sp->fts_array[i]->fts_link = sp->fts_array[i + 1];
	sp->fts_array[nitems - 1]->fts_link = 0;
	return sp->fts_array[0];
}

static int fts_restore_dir(FTS *sp, FTSENT *cur)
{
	if (sp->fts_options & FTS_CWDFD) {
		if (cur->fts_symfd >= 0 || cur->fts_symfd == AT_FDCWD) {
			if (sp->fts_cwd_fd >= 0 && sp->fts_cwd_fd != AT_FDCWD)
				close(sp->fts_cwd_fd);
			sp->fts_cwd_fd = cur->fts_symfd;
			cur->fts_symfd = -1;
		}
		return 0;
	}
	if ((sp->fts_options & FTS_NOCHDIR) || (cur->fts_flags & FTS_DONTCHDIR))
		return 0;
	if (cur->fts_flags & FTS_SYMFOLLOW) {
		if (cur->fts_symfd >= 0) {
			int r = fchdir(cur->fts_symfd);
			int saved = errno;
			close(cur->fts_symfd);
			cur->fts_symfd = -1;
			if (r < 0) {
				errno = saved;
				return -1;
			}
		}
		return 0;
	}
	if (cur->fts_level == FTS_ROOTLEVEL)
		return (sp->fts_rfd >= 0 && fchdir(sp->fts_rfd) < 0) ? -1 : 0;
	return chdir("..") < 0 ? -1 : 0;
}

static int fts_enter_dir(FTS *sp, FTSENT *cur, int dir_fd)
{
	if (sp->fts_options & FTS_CWDFD) {
		int nfd = fcntl(dir_fd, F_DUPFD_CLOEXEC, FTS_MIN_DUP_FD);
		if (nfd < 0)
			return -1;
		cur->fts_symfd = sp->fts_cwd_fd;
		sp->fts_cwd_fd = nfd;
		return 0;
	}
	if (sp->fts_options & FTS_NOCHDIR)
		return 0;
	if (cur->fts_flags & FTS_SYMFOLLOW) {
		cur->fts_symfd = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (cur->fts_symfd < 0) {
			cur->fts_flags |= FTS_DONTCHDIR;
			return -1;
		}
	}
	if (fchdir(dir_fd) < 0) {
		if (cur->fts_symfd >= 0) {
			int saved = errno;
			close(cur->fts_symfd);
			cur->fts_symfd = -1;
			errno = saved;
		}
		cur->fts_flags |= FTS_DONTCHDIR;
		return -1;
	}
	return 0;
}

/*
 * Enter a directory whose children were already pre-fetched by an earlier
 * fts_children() call. Sets p->fts_info to FTS_DNR or FTS_ERR on failure.
 */
static int fts_enter_preloaded_dir(FTS *sp, FTSENT *p)
{
	if (sp->fts_options & FTS_CWDFD) {
		int dfd = openat(sp->fts_cwd_fd, p->fts_accpath,
			O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (dfd < 0) {
			p->fts_info = FTS_DNR;
			p->fts_errno = errno;
			return -1;
		}
		p->fts_symfd = sp->fts_cwd_fd;
		sp->fts_cwd_fd = dfd;
		return 0;
	}
	if (sp->fts_options & FTS_NOCHDIR)
		return 0;

	if (p->fts_flags & FTS_SYMFOLLOW) {
		p->fts_symfd = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (p->fts_symfd < 0) {
			p->fts_flags |= FTS_DONTCHDIR;
			p->fts_info = FTS_ERR;
			p->fts_errno = errno;
			return -1;
		}
	}
	if (chdir(p->fts_accpath) < 0) {
		int saved = errno;
		if (p->fts_symfd >= 0) {
			close(p->fts_symfd);
			p->fts_symfd = -1;
		}
		p->fts_flags |= FTS_DONTCHDIR;
		p->fts_info = FTS_ERR;
		p->fts_errno = saved;
		return -1;
	}
	return 0;
}

static int fts_can_defer_stat(const FTS *sp, enum fts_build_mode mode, unsigned char d_type)
{
	if (sp->fts_compar || d_type == DT_DIR || d_type == DT_UNKNOWN)
		return 0;
	if ((sp->fts_options & FTS_NOSTAT) && !(sp->fts_options & (FTS_XDEV | FTS_MOUNT)))
		return 1;
	if ((sp->fts_options & FTS_DEFER_STAT) &&
	    mode == FTS_BUILD_CHILD &&
	    !(sp->fts_options & FTS_LOGICAL))
		return 1;
	return 0;
}

static FTSENT *fts_build(FTS *sp, enum fts_build_mode mode)
{
	FTSENT *cur = sp->fts_cur;
	int dfd = openat(fts_base_dfd(sp), cur->fts_accpath,
		O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dfd < 0) {
		if (mode == FTS_BUILD_CHILD) {
			cur->fts_info = FTS_DNR;
			cur->fts_errno = errno;
		}
		return 0;
	}

	DIR *dp = fdopendir(dfd);
	if (!dp) {
		int saved = errno;
		close(dfd);
		errno = saved;
		if (mode == FTS_BUILD_CHILD) {
			cur->fts_info = FTS_DNR;
			cur->fts_errno = saved;
		}
		return 0;
	}

	size_t plen = cur->fts_pathlen;
	size_t slash = (plen > 0 && sp->fts_path[plen - 1] != '/') ? 1 : 0;

	FTSENT *head = 0, *tail = 0;
	size_t nitems = 0;
	int entered_chdir = 0;

	if (mode == FTS_BUILD_CHILD && !(sp->fts_options & (FTS_NOCHDIR | FTS_CWDFD))) {
		if (fts_enter_dir(sp, cur, dirfd(dp)) < 0) {
			cur->fts_info = FTS_ERR;
			cur->fts_errno = errno;
			closedir(dp);
			return 0;
		}
		entered_chdir = 1;
	}

	for (;;) {
		errno = 0;
		struct dirent *de = readdir(dp);
		if (!de) {
			if (errno != 0) {
				int saved = errno;
				fts_lfree(head);
				closedir(dp);
				if (entered_chdir && fts_restore_dir(sp, cur) < 0)
					sp->fts_options |= FTS_STOP;
				errno = saved;
				if (mode == FTS_BUILD_CHILD) {
					cur->fts_info = FTS_DNR;
					cur->fts_errno = saved;
				}
				return 0;
			}
			break;
		}

		if (!(sp->fts_options & FTS_SEEDOT) && ISDOT(de->d_name))
			continue;

		size_t namelen = strlen(de->d_name);
		FTSENT *p = fts_alloc(sp, de->d_name, namelen);
		if (!p) {
			fts_lfree(head);
			closedir(dp);
			if (entered_chdir && fts_restore_dir(sp, cur) < 0)
				sp->fts_options |= FTS_STOP;
			sp->fts_options |= FTS_STOP;
			errno = ENOMEM;
			return 0;
		}

		p->fts_level = cur->fts_level + 1;
		p->fts_parent = cur;
		p->fts_pathlen = (unsigned short)(plen + slash + namelen);

		if (mode == FTS_BUILD_NAMES || fts_can_defer_stat(sp, mode, de->d_type)) {
			p->fts_info = FTS_NSOK;
			p->fts_ino = de->d_ino;
		} else {
			p->fts_info = fts_stat_at(sp, dirfd(dp), p->fts_name, p, 0);
		}

		if ((sp->fts_options & FTS_MOUNT) &&
		    p->fts_info != FTS_NS && p->fts_info != FTS_NSOK &&
		    p->fts_dev != sp->fts_dev) {
			free(p);
			continue;
		}

		if (!head)
			head = p;
		else
			tail->fts_link = p;
		tail = p;
		nitems++;
	}

	if (mode == FTS_BUILD_CHILD && (sp->fts_options & FTS_CWDFD) && nitems > 0) {
		if (fts_enter_dir(sp, cur, dirfd(dp)) < 0) {
			int saved = errno;
			fts_lfree(head);
			closedir(dp);
			cur->fts_info = FTS_ERR;
			cur->fts_errno = saved;
			return 0;
		}
	}

	closedir(dp);

	if (nitems == 0) {
		if (entered_chdir && fts_restore_dir(sp, cur) < 0) {
			sp->fts_options |= FTS_STOP;
			return 0;
		}
		errno = 0;
		return 0;
	}

	if (sp->fts_compar && nitems > 1)
		head = fts_sort(sp, head, nitems);

	if (mode == FTS_BUILD_NAMES)
		sp->fts_options |= FTS_NAMEONLY;
	else
		sp->fts_options &= ~FTS_NAMEONLY;

	return head;
}

/* --- Public API --- */

FTS *fts_open(char *const *argv, int options,
              int (*compar)(const FTSENT **, const FTSENT **))
{
	if ((options & ~FTS_OPTIONMASK) ||
	    (options & (FTS_NAMEONLY | FTS_STOP)) ||
	    ((options & FTS_NOCHDIR) && (options & FTS_CWDFD))) {
		errno = EINVAL;
		return 0;
	}
	if (!argv || !*argv) {
		errno = EINVAL;
		return 0;
	}
	if (!(options & (FTS_LOGICAL | FTS_PHYSICAL)))
		options |= FTS_PHYSICAL;
	if (options & FTS_LOGICAL) {
		options |= FTS_NOCHDIR;
		options &= ~(FTS_CWDFD | FTS_NOSTAT | FTS_PHYSICAL);
	}

	FTS *sp = calloc(1, sizeof *sp);
	if (!sp)
		return 0;

	sp->fts_options = options;
	sp->fts_compar = compar;
	sp->fts_rfd = -1;
	sp->fts_cwd_fd = AT_FDCWD;

	if (!(options & (FTS_NOCHDIR | FTS_CWDFD))) {
		sp->fts_rfd = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (sp->fts_rfd < 0)
			sp->fts_options |= FTS_NOCHDIR;
	}

	size_t maxroot = FTS_MIN_ROOT_PATH;
	for (char *const *ap = argv; *ap; ap++) {
		size_t l = strlen(*ap) + 1;
		if (l > maxroot)
			maxroot = l;
	}
	sp->fts_path = malloc(maxroot);
	if (!sp->fts_path) {
		if (sp->fts_rfd >= 0)
			close(sp->fts_rfd);
		free(sp);
		return 0;
	}
	sp->fts_pathlen = (int)maxroot;

	FTSENT *parent = fts_alloc(sp, "", 0);
	if (!parent) {
		free(sp->fts_path);
		if (sp->fts_rfd >= 0)
			close(sp->fts_rfd);
		free(sp);
		return 0;
	}
	parent->fts_level = FTS_ROOTPARENTLEVEL;
	parent->fts_info = FTS_INIT;

	FTSENT *root = 0, *tail = 0;
	size_t nitems = 0;
	for (char *const *ap = argv; *ap; ap++) {
		size_t len = strlen(*ap);
		if (!(options & FTS_VERBATIM) && len > 2 && (*ap)[len - 1] == '/') {
			while (len > 1 && (*ap)[len - 2] == '/')
				len--;
		}
		const char *rname = *ap;
		size_t rnamelen = len;
		if (!(len == 1 && (*ap)[0] == '/')) {
			const char *sl = memrchr(*ap, '/', len);
			if (sl) {
				rname = sl + 1;
				rnamelen = (size_t)((*ap + len) - rname);
			}
		}
		FTSENT *p = fts_alloc_full(sp, rname, rnamelen, *ap, len);
		if (!p) {
			fts_lfree(root);
			free(parent);
			free(sp->fts_path);
			if (sp->fts_rfd >= 0)
				close(sp->fts_rfd);
			free(sp);
			return 0;
		}
		p->fts_level = FTS_ROOTLEVEL;
		p->fts_parent = parent;
		if (compar || !(options & FTS_DEFER_STAT))
			p->fts_info = fts_stat(sp, p, options & FTS_COMFOLLOW);
		else
			p->fts_info = FTS_NSOK;

		if (!root)
			root = p;
		else
			tail->fts_link = p;
		tail = p;
		nitems++;
	}

	if (compar && nitems > 1)
		root = fts_sort(sp, root, nitems);

	parent->fts_link = root;
	sp->fts_cur = parent;
	return sp;
}

static FTSENT *prepare_yield(FTS *sp, FTSENT *p)
{
	if (p->fts_level == FTS_ROOTLEVEL) {
		fts_load(sp, p);
		if (p->fts_info == FTS_NSOK && !(sp->fts_options & FTS_NOSTAT))
			p->fts_info = fts_stat(sp, p, sp->fts_options & FTS_COMFOLLOW);
		if (p->fts_info == FTS_D)
			sp->fts_dev = p->fts_dev;
	} else {
		FTSENT *parent = p->fts_parent;
		size_t plen = parent->fts_pathlen;
		size_t slash = (plen > 0 && sp->fts_path[plen - 1] != '/') ? 1 : 0;
		if (fts_palloc(sp, plen + slash + p->fts_namelen + 1) < 0) {
			sp->fts_options |= FTS_STOP;
			return 0;
		}
		char *cp = sp->fts_path + plen;
		if (slash)
			*cp++ = '/';
		memcpy(cp, p->fts_name, p->fts_namelen + 1);
		p->fts_path = sp->fts_path;
		p->fts_pathlen = (unsigned short)(plen + slash + p->fts_namelen);
		p->fts_accpath = (sp->fts_options & FTS_NOCHDIR) ? p->fts_path : p->fts_name;

		if (p->fts_instr == FTS_FOLLOW) {
			p->fts_instr = FTS_NOINSTR;
			p->fts_flags |= FTS_FOLLOWED | FTS_SYMFOLLOW;
			p->fts_info = fts_stat(sp, p, 1);
		} else if (p->fts_info == FTS_NSOK && !(sp->fts_options & FTS_NOSTAT)) {
			p->fts_info = fts_stat(sp, p, 0);
		}
	}

	if (fts_check_dir_cycle(sp, p) < 0)
		return 0;
	return p;
}

/*
 * Advance through a sibling list, dropping FTS_SKIP entries and non-root
 * FTS_MOUNT cross-device entries. Returns the first yieldable entry (storing
 * it in sp->fts_cur), or NULL if the list was exhausted or an error set
 * FTS_STOP.
 */
static FTSENT *fts_next_in_list(FTS *sp, FTSENT *cur)
{
	while (cur) {
		if (cur->fts_instr == FTS_SKIP) {
			FTSENT *next = cur->fts_link;
			free(cur);
			cur = next;
			continue;
		}
		FTSENT *res = prepare_yield(sp, cur);
		if (!res) {
			fts_lfree(cur);
			return 0;
		}
		if ((sp->fts_options & FTS_MOUNT) &&
		    res->fts_level > FTS_ROOTLEVEL &&
		    res->fts_info != FTS_NS && res->fts_info != FTS_NSOK &&
		    res->fts_dev != sp->fts_dev) {
			FTSENT *next = res->fts_link;
			if (res->fts_info == FTS_D)
				cycle_remove(sp, res);
			free(res);
			cur = next;
			continue;
		}
		sp->fts_cur = res;
		return res;
	}
	return 0;
}

FTSENT *fts_read(FTS *sp)
{
	if (!sp || !sp->fts_cur || (sp->fts_options & FTS_STOP))
		return 0;

	FTSENT *p = sp->fts_cur;
	unsigned short instr = p->fts_instr;
	p->fts_instr = FTS_NOINSTR;

	if (instr == FTS_AGAIN) {
		if (p->fts_info == FTS_D)
			cycle_remove(sp, p);
		p->fts_info = fts_stat(sp, p, (p->fts_flags & FTS_FOLLOWED) != 0);
		if (fts_check_dir_cycle(sp, p) < 0)
			return 0;
		return p;
	}

	if (instr == FTS_FOLLOW &&
	    (p->fts_info == FTS_SL || p->fts_info == FTS_SLNONE)) {
		p->fts_flags |= FTS_FOLLOWED | FTS_SYMFOLLOW;
		p->fts_info = fts_stat(sp, p, 1);
		if (p->fts_level == FTS_ROOTLEVEL && p->fts_info == FTS_D)
			sp->fts_dev = p->fts_dev;
		if (fts_check_dir_cycle(sp, p) < 0)
			return 0;
		return p;
	}

	if (p->fts_info == FTS_D) {
		if (instr == FTS_SKIP ||
		    ((sp->fts_options & FTS_XDEV) && p->fts_dev != sp->fts_dev)) {
			if (sp->fts_child) {
				fts_lfree(sp->fts_child);
				sp->fts_child = 0;
			}
			sp->fts_options &= ~FTS_NAMEONLY;
			cycle_remove(sp, p);
			p->fts_info = FTS_DP;
			return p;
		}

		FTSENT *child = sp->fts_child;
		if (child) {
			sp->fts_child = 0;
			sp->fts_options &= ~FTS_NAMEONLY;
			if (fts_enter_preloaded_dir(sp, p) < 0) {
				fts_lfree(child);
				cycle_remove(sp, p);
				return p;
			}
		} else {
			child = fts_build(sp, FTS_BUILD_CHILD);
			if (!child) {
				if (sp->fts_options & FTS_STOP)
					return 0;
				cycle_remove(sp, p);
				if (p->fts_info != FTS_DNR && p->fts_info != FTS_ERR)
					p->fts_info = FTS_DP;
				return p;
			}
		}

		FTSENT *res = fts_next_in_list(sp, child);
		if (res)
			return res;
		if (sp->fts_options & FTS_STOP)
			return 0;

		/* Every child was skipped or filtered: restore cwd and yield FTS_DP. */
		if (fts_restore_dir(sp, p) < 0) {
			sp->fts_options |= FTS_STOP;
			return 0;
		}
		cycle_remove(sp, p);
		p->fts_info = FTS_DP;
		return p;
	}

	/* Initial descent from the FTS_INIT root-parent sentinel. */
	if (p->fts_info == FTS_INIT) {
		FTSENT *root = p->fts_link;
		p->fts_link = 0;
		FTSENT *res = fts_next_in_list(sp, root);
		if (res)
			return res;
		if (sp->fts_options & FTS_STOP)
			return 0;
		free(p);
		sp->fts_cur = 0;
		errno = 0;
		return 0;
	}

	/* Advance to the next sibling, or ascend and yield the parent as FTS_DP. */
	for (;;) {
		FTSENT *next = p->fts_link;
		FTSENT *parent = p->fts_parent;
		free(p);

		FTSENT *res = fts_next_in_list(sp, next);
		if (res)
			return res;
		if (sp->fts_options & FTS_STOP)
			return 0;

		if (parent->fts_level == FTS_ROOTPARENTLEVEL) {
			free(parent);
			sp->fts_cur = 0;
			errno = 0;
			return 0;
		}

		if (fts_restore_dir(sp, parent) < 0) {
			sp->fts_cur = parent;
			sp->fts_options |= FTS_STOP;
			return 0;
		}
		sp->fts_path[parent->fts_pathlen] = '\0';
		parent->fts_path = sp->fts_path;
		if (parent->fts_level != FTS_ROOTLEVEL) {
			parent->fts_accpath = (sp->fts_options & FTS_NOCHDIR)
				? parent->fts_path : parent->fts_name;
		}

		cycle_remove(sp, parent);
		parent->fts_info = FTS_DP;
		sp->fts_cur = parent;
		return parent;
	}
}

FTSENT *fts_children(FTS *sp, int instr)
{
	if (!sp || (instr != 0 && instr != FTS_NAMEONLY)) {
		errno = EINVAL;
		return 0;
	}
	errno = 0;
	FTSENT *cur = sp->fts_cur;
	if (!cur || (sp->fts_options & FTS_STOP))
		return 0;
	if (cur->fts_info == FTS_INIT)
		return cur->fts_link;
	if (cur->fts_info != FTS_D)
		return 0;
	if (sp->fts_child) {
		if (instr == 0 && (sp->fts_options & FTS_NAMEONLY)) {
			int dir_fd = openat(fts_base_dfd(sp), cur->fts_accpath,
				O_RDONLY | O_DIRECTORY | O_CLOEXEC);
			if (dir_fd >= 0) {
				for (FTSENT *c = sp->fts_child; c; c = c->fts_link) {
					if (c->fts_info == FTS_NSOK && !(sp->fts_options & FTS_NOSTAT))
						c->fts_info = fts_stat_at(sp, dir_fd, c->fts_name, c, 0);
				}
				close(dir_fd);
			}
			sp->fts_options &= ~FTS_NAMEONLY;
		}
		return sp->fts_child;
	}
	sp->fts_child = fts_build(sp, instr == FTS_NAMEONLY ? FTS_BUILD_NAMES : FTS_BUILD_READ);
	return sp->fts_child;
}

int fts_set(FTS *sp, FTSENT *p, int instr)
{
	(void)sp;
	if (instr != 0 && instr != FTS_AGAIN && instr != FTS_FOLLOW &&
	    instr != FTS_NOINSTR && instr != FTS_SKIP) {
		errno = EINVAL;
		return 1;
	}
	p->fts_instr = (unsigned short)instr;
	return 0;
}

int fts_close(FTS *sp)
{
	int r = 0;
	int saved = 0;

	if (!sp)
		return 0;

	if (sp->fts_child)
		fts_lfree(sp->fts_child);

	FTSENT *p = sp->fts_cur;
	while (p) {
		FTSENT *parent = p->fts_parent;
		if (p->fts_info == FTS_INIT) {
			fts_lfree(p->fts_link);
			free(p);
			break;
		}
		fts_lfree(p);
		p = parent;
	}

	if (sp->fts_cwd_fd >= 0 && sp->fts_cwd_fd != AT_FDCWD) {
		if (close(sp->fts_cwd_fd) < 0 && r == 0) {
			r = -1;
			saved = errno;
		}
	}
	if (sp->fts_rfd >= 0) {
		if (!(sp->fts_options & (FTS_NOCHDIR | FTS_CWDFD))) {
			if (fchdir(sp->fts_rfd) < 0 && r == 0) {
				r = -1;
				saved = errno;
			}
		}
		if (close(sp->fts_rfd) < 0 && r == 0) {
			r = -1;
			saved = errno;
		}
	}

	free(sp->fts_cycle_ht);
	free(sp->fts_array);
	free(sp->fts_path);
	free(sp);

	if (r < 0)
		errno = saved;
	return r;
}

weak_alias(fts_open, fts64_open);
weak_alias(fts_read, fts64_read);
weak_alias(fts_children, fts64_children);
weak_alias(fts_set, fts64_set);
weak_alias(fts_close, fts64_close);
