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

#define BCHILD 1
#define BNAMES 2
#define BREAD  3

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
	if (al < sizeof(void *)) al = sizeof(void *);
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

static int fts_palloc(FTS *sp, size_t more)
{
	size_t curlen = (size_t)sp->fts_pathlen;
	if (more <= curlen)
		return 0;
	size_t need = curlen + more + 256;
	if (need < curlen) {
		errno = ENAMETOOLONG;
		return -1;
	}
	char *np = realloc(sp->fts_path, need);
	if (!np)
		return -1;
	sp->fts_path = np;
	sp->fts_pathlen = (int)need;
	return 0;
}

static void fts_load(FTS *sp, FTSENT *p)
{
	size_t len = p->fts_pathlen;
	memcpy(sp->fts_path, p->fts_accpath, len + 1);
	p->fts_path = sp->fts_path;
}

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
		size_t ncap = sp->fts_cycle_cap ? sp->fts_cycle_cap * 2 : 64;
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

static unsigned short fts_stat_at(FTS *sp, int dir_fd, const char *path,
                                  FTSENT *p, int follow)
{
	struct stat *sbp = p->fts_statp;
	int saved_errno;

	if (p->fts_level == FTS_ROOTLEVEL && (sp->fts_options & FTS_COMFOLLOW))
		follow = 1;

	if ((sp->fts_options & FTS_LOGICAL) || follow) {
		if (fstatat(dir_fd, path, sbp, 0) < 0) {
			saved_errno = errno;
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
	} else {
		if (fstatat(dir_fd, path, sbp, AT_SYMLINK_NOFOLLOW) < 0) {
			p->fts_errno = errno;
			memset(sbp, 0, sizeof *sbp);
			return FTS_NS;
		}
	}

	p->fts_errno = 0;
	p->fts_ino = sbp->st_ino;
	p->fts_dev = sbp->st_dev;
	p->fts_nlink = sbp->st_nlink;

	if (S_ISDIR(sbp->st_mode)) {
		if (p->fts_level != FTS_ROOTLEVEL && ISDOT(p->fts_name))
			return FTS_DOT;
		return FTS_D;
	}
	if (S_ISLNK(sbp->st_mode))
		return FTS_SL;
	if (S_ISREG(sbp->st_mode))
		return FTS_F;
	return FTS_DEFAULT;
}

static unsigned short fts_stat(FTS *sp, FTSENT *p, int follow)
{
	int dfd = (sp->fts_options & FTS_CWDFD) ? sp->fts_cwd_fd : AT_FDCWD;
	return fts_stat_at(sp, dfd, p->fts_accpath, p, follow);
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
	if (sp->fts_options & FTS_NOCHDIR)
		return 0;
	if (cur->fts_flags & FTS_DONTCHDIR)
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
	if (cur->fts_level == FTS_ROOTLEVEL) {
		if (sp->fts_rfd >= 0 && fchdir(sp->fts_rfd) < 0)
			return -1;
		return 0;
	}
	if (chdir("..") < 0)
		return -1;
	return 0;
}

static int fts_enter_dir(FTS *sp, FTSENT *cur, int dir_fd)
{
	if (sp->fts_options & FTS_CWDFD) {
		int nfd = fcntl(dir_fd, F_DUPFD_CLOEXEC, 3);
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

static FTSENT *fts_build(FTS *sp, int type)
{
	FTSENT *cur = sp->fts_cur;
	int base_fd = (sp->fts_options & FTS_CWDFD) ? sp->fts_cwd_fd : AT_FDCWD;
	int dfd = openat(base_fd, cur->fts_accpath, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dfd < 0) {
		if (type == BCHILD) {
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
		if (type == BCHILD) {
			cur->fts_info = FTS_DNR;
			cur->fts_errno = saved;
		}
		return 0;
	}

	size_t plen = cur->fts_pathlen;
	size_t slash = (plen > 0 && sp->fts_path[plen - 1] != '/') ? 1 : 0;

	FTSENT *head = 0, *tail = 0;
	size_t nitems = 0;
	int descend_err = 0;

	if (type == BCHILD && !(sp->fts_options & (FTS_NOCHDIR | FTS_CWDFD))) {
		if (fts_enter_dir(sp, cur, dirfd(dp)) < 0) {
			cur->fts_info = FTS_ERR;
			cur->fts_errno = errno;
			closedir(dp);
			return 0;
		}
		descend_err = 1; /* entered directory in chdir mode */
	}

	for (;;) {
		errno = 0;
		struct dirent *de = readdir(dp);
		if (!de) {
			if (errno != 0) {
				int saved = errno;
				fts_lfree(head);
				closedir(dp);
				if (descend_err && fts_restore_dir(sp, cur) < 0)
					sp->fts_options |= FTS_STOP;
				errno = saved;
				if (type == BCHILD) {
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
			if (descend_err && fts_restore_dir(sp, cur) < 0)
				sp->fts_options |= FTS_STOP;
			sp->fts_options |= FTS_STOP;
			errno = ENOMEM;
			return 0;
		}

		p->fts_level = cur->fts_level + 1;
		p->fts_parent = cur;
		p->fts_pathlen = (unsigned short)(plen + slash + namelen);

		if (type == BNAMES) {
			p->fts_info = FTS_NSOK;
			p->fts_ino = de->d_ino;
		} else if ((sp->fts_options & FTS_NOSTAT) &&
		           !sp->fts_compar &&
		           !(sp->fts_options & (FTS_XDEV | FTS_MOUNT)) &&
		           de->d_type != DT_DIR && de->d_type != DT_UNKNOWN) {
			p->fts_info = FTS_NSOK;
			p->fts_ino = de->d_ino;
		} else if ((sp->fts_options & FTS_DEFER_STAT) &&
		           !sp->fts_compar &&
		           type == BCHILD &&
		           !(sp->fts_options & FTS_LOGICAL) &&
		           de->d_type != DT_DIR && de->d_type != DT_UNKNOWN) {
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

	if (type == BCHILD && (sp->fts_options & FTS_CWDFD) && nitems > 0) {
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
		if (descend_err && fts_restore_dir(sp, cur) < 0) {
			sp->fts_options |= FTS_STOP;
			return 0;
		}
		errno = 0;
		return 0;
	}

	if (sp->fts_compar && nitems > 1)
		head = fts_sort(sp, head, nitems);

	if (type == BNAMES)
		sp->fts_options |= FTS_NAMEONLY;
	else
		sp->fts_options &= ~FTS_NAMEONLY;

	return head;
}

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

	size_t maxroot = 1024;
	for (char *const *ap = argv; *ap; ap++) {
		size_t l = strlen(*ap) + 1;
		if (l > maxroot)
			maxroot = l;
	}
	sp->fts_path = malloc(maxroot);
	if (!sp->fts_path) {
		if (sp->fts_rfd >= 0) close(sp->fts_rfd);
		free(sp);
		return 0;
	}
	sp->fts_pathlen = (int)maxroot;

	FTSENT *parent = fts_alloc(sp, "", 0);
	if (!parent) {
		free(sp->fts_path);
		if (sp->fts_rfd >= 0) close(sp->fts_rfd);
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
			const char *sl = 0;
			for (size_t i = 0; i < len; i++) {
				if ((*ap)[i] == '/')
					sl = *ap + i;
			}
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
			if (sp->fts_rfd >= 0) close(sp->fts_rfd);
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

	if (p->fts_info == FTS_D) {
		FTSENT *anc = cycle_find(sp, p);
		if (anc) {
			p->fts_cycle = anc;
			p->fts_info = FTS_DC;
		} else if (cycle_insert(sp, p) < 0) {
			sp->fts_options |= FTS_STOP;
			errno = ENOMEM;
			return 0;
		}
	}

	return p;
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
		if (p->fts_info == FTS_D) {
			FTSENT *anc = cycle_find(sp, p);
			if (anc) {
				p->fts_cycle = anc;
				p->fts_info = FTS_DC;
			} else if (cycle_insert(sp, p) < 0) {
				sp->fts_options |= FTS_STOP;
				errno = ENOMEM;
				return 0;
			}
		}
		return p;
	}

	if (instr == FTS_FOLLOW &&
	    (p->fts_info == FTS_SL || p->fts_info == FTS_SLNONE)) {
		p->fts_flags |= FTS_FOLLOWED | FTS_SYMFOLLOW;
		p->fts_info = fts_stat(sp, p, 1);
		if (p->fts_level == FTS_ROOTLEVEL && p->fts_info == FTS_D)
			sp->fts_dev = p->fts_dev;
		if (p->fts_info == FTS_D) {
			FTSENT *anc = cycle_find(sp, p);
			if (anc) {
				p->fts_cycle = anc;
				p->fts_info = FTS_DC;
			} else if (cycle_insert(sp, p) < 0) {
				sp->fts_options |= FTS_STOP;
				errno = ENOMEM;
				return 0;
			}
		}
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
			if (sp->fts_options & FTS_CWDFD) {
				int dfd = openat(sp->fts_cwd_fd, p->fts_accpath,
					O_RDONLY | O_DIRECTORY | O_CLOEXEC);
				if (dfd < 0) {
					fts_lfree(child);
					cycle_remove(sp, p);
					p->fts_info = FTS_DNR;
					p->fts_errno = errno;
					return p;
				}
				p->fts_symfd = sp->fts_cwd_fd;
				sp->fts_cwd_fd = dfd;
			} else if (!(sp->fts_options & FTS_NOCHDIR)) {
				if (p->fts_flags & FTS_SYMFOLLOW) {
					p->fts_symfd = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
					if (p->fts_symfd < 0) {
						fts_lfree(child);
						cycle_remove(sp, p);
						p->fts_flags |= FTS_DONTCHDIR;
						p->fts_info = FTS_ERR;
						p->fts_errno = errno;
						return p;
					}
				}
				if (chdir(p->fts_accpath) < 0) {
					int saved = errno;
					if (p->fts_symfd >= 0) {
						close(p->fts_symfd);
						p->fts_symfd = -1;
					}
					fts_lfree(child);
					cycle_remove(sp, p);
					p->fts_flags |= FTS_DONTCHDIR;
					p->fts_info = FTS_ERR;
					p->fts_errno = saved;
					return p;
				}
			}
		} else {
			child = fts_build(sp, BCHILD);
			if (!child) {
				if (sp->fts_options & FTS_STOP)
					return 0;
				if (p->fts_info == FTS_DNR || p->fts_info == FTS_ERR) {
					cycle_remove(sp, p);
					return p;
				}
				cycle_remove(sp, p);
				p->fts_info = FTS_DP;
				return p;
			}
		}

		/* Enter child list */
		while (child) {
			if (child->fts_instr == FTS_SKIP) {
				FTSENT *next = child->fts_link;
				free(child);
				child = next;
				continue;
			}
			FTSENT *res = prepare_yield(sp, child);
			if (!res) {
				fts_lfree(child);
				return 0;
			}
			if ((sp->fts_options & FTS_MOUNT) &&
			    res->fts_info != FTS_NS && res->fts_info != FTS_NSOK &&
			    res->fts_dev != sp->fts_dev) {
				FTSENT *next = res->fts_link;
				if (res->fts_info == FTS_D)
					cycle_remove(sp, res);
				free(res);
				child = next;
				continue;
			}
			sp->fts_cur = res;
			return res;
		}

		/* All children skipped/filtered: restore dir and return FTS_DP */
		if (fts_restore_dir(sp, p) < 0) {
			sp->fts_options |= FTS_STOP;
			return 0;
		}
		cycle_remove(sp, p);
		p->fts_info = FTS_DP;
		return p;
	}

	/* Advance to next sibling or ascend to parent */
	if (p->fts_info == FTS_INIT) {
		FTSENT *root = p->fts_link;
		p->fts_link = 0;
		while (root) {
			if (root->fts_instr == FTS_SKIP) {
				FTSENT *next = root->fts_link;
				free(root);
				root = next;
				continue;
			}
			FTSENT *res = prepare_yield(sp, root);
			if (!res) {
				fts_lfree(root);
				return 0;
			}
			sp->fts_cur = res;
			return res;
		}
		free(p);
		sp->fts_cur = 0;
		errno = 0;
		return 0;
	}

	for (;;) {
		FTSENT *next = p->fts_link;
		FTSENT *parent = p->fts_parent;
		free(p);

		while (next) {
			if (next->fts_instr == FTS_SKIP) {
				FTSENT *skip = next->fts_link;
				free(next);
				next = skip;
				continue;
			}
			FTSENT *res = prepare_yield(sp, next);
			if (!res) {
				fts_lfree(next);
				return 0;
			}
			if ((sp->fts_options & FTS_MOUNT) &&
			    res->fts_level > FTS_ROOTLEVEL &&
			    res->fts_info != FTS_NS && res->fts_info != FTS_NSOK &&
			    res->fts_dev != sp->fts_dev) {
				FTSENT *skip = res->fts_link;
				if (res->fts_info == FTS_D)
					cycle_remove(sp, res);
				free(res);
				next = skip;
				continue;
			}
			sp->fts_cur = res;
			return res;
		}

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
		if (parent->fts_level != FTS_ROOTLEVEL)
			parent->fts_accpath = (sp->fts_options & FTS_NOCHDIR)
				? parent->fts_path : parent->fts_name;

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
			int dfd = (sp->fts_options & FTS_CWDFD) ? sp->fts_cwd_fd : AT_FDCWD;
			int dir_fd = openat(dfd, cur->fts_accpath, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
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
	sp->fts_child = fts_build(sp, instr == FTS_NAMEONLY ? BNAMES : BREAD);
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
