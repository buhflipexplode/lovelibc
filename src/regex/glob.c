#define _GNU_SOURCE
#include <glob.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <dirent.h>
#include <limits.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <stddef.h>
#include <unistd.h>
#include <pwd.h>

#define GLOB_MAX_BRACE_DEPTH 256

struct match {
	struct match *next;
	char *name;
};

static inline void *glob_opendir(const char *path, int flags, const glob_t *g)
{
	return (flags & GLOB_ALTDIRFUNC) ? g->gl_opendir(path) : opendir(path);
}

static inline struct dirent *glob_readdir(void *dir, int flags, const glob_t *g)
{
	return (flags & GLOB_ALTDIRFUNC) ? g->gl_readdir(dir) : readdir(dir);
}

static inline void glob_closedir(void *dir, int flags, const glob_t *g)
{
	if (flags & GLOB_ALTDIRFUNC)
		g->gl_closedir(dir);
	else
		closedir(dir);
}

static inline int glob_stat(const char *path, struct stat *st, int flags, const glob_t *g)
{
	return (flags & GLOB_ALTDIRFUNC) ? g->gl_stat(path, st) : stat(path, st);
}

static inline int glob_lstat(const char *path, struct stat *st, int flags, const glob_t *g)
{
	return (flags & GLOB_ALTDIRFUNC) ? g->gl_lstat(path, st) : lstat(path, st);
}

/*
 * Allocate match->name separately from the list node so gl_pathv[i] owns an
 * independent heap buffer that callers may free or replace before globfree().
 */
static int append(struct match **tail, const char *name, size_t len, int mark)
{
	struct match *new = malloc(sizeof(struct match));
	if (!new) return -1;
	new->name = malloc(len + 2);
	if (!new->name) {
		free(new);
		return -1;
	}
	(*tail)->next = new;
	new->next = NULL;
	memcpy(new->name, name, len + 1);
	if (mark && len && name[len - 1] != '/') {
		new->name[len] = '/';
		new->name[len + 1] = 0;
	}
	*tail = new;
	return 0;
}

static int do_glob(char *buf, size_t pos, int type, char *pat, int flags,
                   int (*errfunc)(const char *path, int err),
                   struct match **tail, glob_t *g)
{
	/* If neither GLOB_MARK nor GLOB_ONLYDIR is used, we don't care about type. */
	if (!type && !(flags & (GLOB_MARK | GLOB_ONLYDIR))) type = DT_REG;

	/* Special-case the remaining pattern being all slashes, in
	 * which case we can use caller-passed type if it's a dir. */
	if (*pat && type != DT_DIR) type = 0;
	while (pos + 1 < PATH_MAX && *pat == '/') buf[pos++] = *pat++;

	/* Consume maximal [escaped-]literal prefix of pattern, copying
	 * and un-escaping it to the running buffer as we go. */
	ptrdiff_t i = 0, j = 0;
	int in_bracket = 0, overflow = 0;
	for (; pat[i] != '*' && pat[i] != '?' && (!in_bracket || pat[i] != ']'); i++) {
		if (!pat[i]) {
			if (overflow) return 0;
			pat += i;
			pos += j;
			i = j = 0;
			break;
		} else if (pat[i] == '[') {
			in_bracket = 1;
		} else if (pat[i] == '\\' && !(flags & GLOB_NOESCAPE)) {
			/* Backslashes inside a bracket are (at least by
			 * our interpretation) non-special, so if next
			 * char is ']' we have a complete expression. */
			if (in_bracket && pat[i + 1] == ']') break;
			/* Unpaired final backslash never matches. */
			if (!pat[i + 1]) return 0;
			i++;
		}
		if (pat[i] == '/') {
			if (overflow) return 0;
			in_bracket = 0;
			pat += i + 1;
			i = -1;
			pos += j + 1;
			j = -1;
		}
		/* Only store a character if it fits in the buffer, but if
		 * a potential bracket expression is open, the overflow
		 * must be remembered and handled later only if the bracket
		 * is unterminated (and thereby a literal), so as not to
		 * disallow long bracket expressions with short matches. */
		if (pos + (j + 1) < PATH_MAX) {
			buf[pos + j++] = pat[i];
		} else if (in_bracket) {
			overflow = 1;
		} else {
			return 0;
		}
		/* If we consume any new components, the caller-passed type
		 * or dummy type from above is no longer valid. */
		type = 0;
	}
	buf[pos] = 0;
	if (!*pat) {
		/* If we consumed any components above, or if GLOB_MARK / GLOB_ONLYDIR
		 * is requested and we don't yet know if the match is a dir, we must
		 * confirm the file exists and/or determine its target type.
		 *
		 * Symlink type is inconclusive for dir checks; try stat() first
		 * to resolve symlink targets, falling back to lstat() so broken
		 * symlinks still count as existing entries when allowed. */
		struct stat st;
		if ((flags & (GLOB_MARK | GLOB_ONLYDIR)) &&
		    (!type || type == DT_LNK) &&
		    !glob_stat(buf, &st, flags, g)) {
			type = S_ISDIR(st.st_mode) ? DT_DIR : DT_REG;
		}
		if (!type && glob_lstat(buf, &st, flags, g)) {
			if (errno != ENOENT && (errfunc(buf, errno) || (flags & GLOB_ERR)))
				return GLOB_ABORTED;
			return 0;
		}
		if ((flags & GLOB_ONLYDIR) && type != DT_DIR)
			return 0;
		if (append(tail, buf, pos, (flags & GLOB_MARK) && type == DT_DIR))
			return GLOB_NOSPACE;
		return 0;
	}
	char *p2 = strchr(pat, '/'), saved_sep = '/';
	/* Check if the '/' was escaped and, if so, remove the escape char
	 * so that it will not be unpaired when passed to fnmatch. */
	if (p2 && !(flags & GLOB_NOESCAPE)) {
		char *p;
		for (p = p2; p > pat && p[-1] == '\\'; p--);
		if ((p2 - p) % 2) {
			p2--;
			saved_sep = '\\';
		}
	}
	void *dir = glob_opendir(pos ? buf : ".", flags, g);
	if (!dir) {
		if (errfunc(buf, errno) || (flags & GLOB_ERR))
			return GLOB_ABORTED;
		return 0;
	}
	int old_errno = errno;
	struct dirent *de;
	while (errno = 0, (de = glob_readdir(dir, flags, g)) != NULL) {
		/* Quickly skip non-directories when there's pattern left or GLOB_ONLYDIR is set. */
		if ((p2 || (flags & GLOB_ONLYDIR)) &&
		    de->d_type && de->d_type != DT_DIR && de->d_type != DT_LNK)
			continue;

		size_t l = strlen(de->d_name);
		if (l >= PATH_MAX - pos) continue;

		if (p2) *p2 = 0;

		int fnm_flags = ((flags & GLOB_NOESCAPE) ? FNM_NOESCAPE : 0)
			| ((!(flags & GLOB_PERIOD)) ? FNM_PERIOD : 0);

		if (fnmatch(pat, de->d_name, fnm_flags))
			continue;

		/* With GLOB_PERIOD, don't allow matching . or .. unless
		 * fnmatch would match them with FNM_PERIOD rules in effect. */
		if (p2 && (flags & GLOB_PERIOD) && de->d_name[0] == '.'
		    && (!de->d_name[1] || (de->d_name[1] == '.' && !de->d_name[2]))
		    && fnmatch(pat, de->d_name, fnm_flags | FNM_PERIOD))
			continue;

		memcpy(buf + pos, de->d_name, l + 1);
		if (p2) *p2 = saved_sep;
		int r = do_glob(buf, pos + l, de->d_type, p2 ? p2 : "", flags, errfunc, tail, g);
		if (r) {
			glob_closedir(dir, flags, g);
			return r;
		}
	}
	int readerr = errno;
	if (p2) *p2 = saved_sep;
	glob_closedir(dir, flags, g);
	if (readerr && (errfunc(buf, readerr) || (flags & GLOB_ERR)))
		return GLOB_ABORTED;
	errno = old_errno;
	return 0;
}

static int ignore_err(const char *path, int err)
{
	(void)path;
	(void)err;
	return 0;
}

static void freelist(struct match *head)
{
	struct match *match, *next;
	for (match = head->next; match; match = next) {
		next = match->next;
		free(match->name);
		free(match);
	}
}

static int sort(const void *a, const void *b)
{
	return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int expand_tilde(char **pat, char *buf, size_t *pos)
{
	char *p = *pat + 1;
	size_t i = 0;

	char delim, *name_end = __strchrnul(p, '/');
	if ((delim = *name_end)) *name_end++ = 0;
	*pat = name_end;

	char *home = *p ? NULL : getenv("HOME");
	if (!home) {
		struct passwd pw, *res;
		switch (*p ? getpwnam_r(p, &pw, buf, PATH_MAX, &res)
		           : getpwuid_r(getuid(), &pw, buf, PATH_MAX, &res)) {
		case ENOMEM:
			return GLOB_NOSPACE;
		case 0:
			if (!res)
		default:
				return GLOB_NOMATCH;
		}
		home = pw.pw_dir;
	}
	while (i < PATH_MAX - 2 && *home)
		buf[i++] = *home++;
	if (*home)
		return GLOB_NOMATCH;
	if ((buf[i] = delim))
		buf[++i] = 0;
	*pos = i;
	return 0;
}

/*
 * Locate the first expandable '{a,b,...}' group. Under GLOB_BRACE rules, a
 * brace pair without a top-level comma (e.g. '{singleton}') is treated as
 * literal text rather than an alternation group.
 */
static int find_brace(const char *pat, int noesc, const char **open_out, const char **close_out)
{
	for (const char *p = pat; *p; p++) {
		if (!noesc && *p == '\\') {
			if (!p[1]) break;
			p++;
			continue;
		}
		if (*p != '{') continue;
		int depth = 1, has_comma = 0;
		for (const char *q = p + 1; *q && depth > 0; q++) {
			if (!noesc && *q == '\\') {
				if (!q[1]) break;
				q++;
				continue;
			}
			if (*q == '{') {
				depth++;
			} else if (*q == '}') {
				if (--depth == 0) {
					if (has_comma) {
						*open_out = p;
						*close_out = q;
						return 1;
					}
					break;
				}
			} else if (*q == ',' && depth == 1) {
				has_comma = 1;
			}
		}
	}
	return 0;
}

static int has_magic(const char *pat, int flags)
{
	int noesc = flags & GLOB_NOESCAPE;
	if (flags & GLOB_BRACE) {
		const char *o, *c;
		if (find_brace(pat, noesc, &o, &c))
			return 1;
	}
	for (const char *p = pat; *p; p++) {
		if (!noesc && *p == '\\') {
			if (!p[1]) break;
			p++;
			continue;
		}
		if (*p == '*' || *p == '?')
			return 1;
		if (*p == '[') {
			for (const char *q = p + 1; *q; q++) {
				if (!noesc && *q == '\\') {
					if (!q[1]) break;
					q++;
					continue;
				}
				if (*q == ']')
					return 1;
			}
		}
	}
	return 0;
}

static int glob_one(const char *pat, char *buf, int flags,
                    int (*errfunc)(const char *path, int err),
                    struct match **tail, glob_t *g)
{
	if (!*pat) return 0;
	char *p = strdup(pat);
	if (!p) return GLOB_NOSPACE;
	buf[0] = 0;
	size_t pos = 0;
	char *s = p;
	int error = 0;
	if ((flags & (GLOB_TILDE | GLOB_TILDE_CHECK)) && *p == '~')
		error = expand_tilde(&s, buf, &pos);
	if (!error)
		error = do_glob(buf, pos, 0, s, flags, errfunc, tail, g);
	free(p);
	return error;
}

static int glob_brace(const char *pat, char *buf, int flags,
                      int (*errfunc)(const char *path, int err),
                      struct match **tail, glob_t *g, int depth)
{
	const char *open, *close;
	int noesc = flags & GLOB_NOESCAPE;
	if (depth >= GLOB_MAX_BRACE_DEPTH || !find_brace(pat, noesc, &open, &close))
		return glob_one(pat, buf, flags, errfunc, tail, g);

	size_t prefix_len = (size_t)(open - pat);
	const char *suffix = close + 1;
	size_t suffix_len = strlen(suffix);
	const char *cur = open + 1;
	int nested = 0;
	int pending_err = 0;

	for (const char *p = cur; p <= close; p++) {
		if (p < close && !noesc && *p == '\\') {
			if (p + 1 < close) p++;
			continue;
		}
		if (p < close && *p == '{') {
			nested++;
			continue;
		}
		if (p < close && *p == '}') {
			if (nested > 0) nested--;
			continue;
		}
		if ((p < close && *p == ',' && nested == 0) || p == close) {
			size_t alt_len = (size_t)(p - cur);
			char *branch = malloc(prefix_len + alt_len + suffix_len + 1);
			if (!branch) return GLOB_NOSPACE;
			memcpy(branch, pat, prefix_len);
			memcpy(branch + prefix_len, cur, alt_len);
			memcpy(branch + prefix_len + alt_len, suffix, suffix_len + 1);

			int r = glob_brace(branch, buf, flags, errfunc, tail, g, depth + 1);
			free(branch);
			if (r == GLOB_NOSPACE || r == GLOB_ABORTED)
				return r;
			if (r && !pending_err)
				pending_err = r;
			cur = p + 1;
		}
	}
	return pending_err;
}

int glob(const char *restrict pat, int flags,
         int (*errfunc)(const char *path, int err), glob_t *restrict g)
{
	struct match head = { .next = NULL }, *tail = &head;
	size_t cnt, i;
	size_t offs = (flags & GLOB_DOOFFS) ? g->gl_offs : 0;
	int error = 0;
	char buf[PATH_MAX];

	if (!errfunc) errfunc = ignore_err;

	g->gl_flags = flags;
	if (!(flags & GLOB_APPEND)) {
		g->gl_offs = offs;
		g->gl_pathc = 0;
		g->gl_pathv = NULL;
	}

	if (*pat) {
		if (flags & GLOB_BRACE)
			error = glob_brace(pat, buf, flags, errfunc, &tail, g, 0);
		else
			error = glob_one(pat, buf, flags, errfunc, &tail, g);
	}

	if (error == GLOB_NOSPACE) {
		freelist(&head);
		return error;
	}

	for (cnt = 0, tail = head.next; tail; tail = tail->next, cnt++);
	if (cnt && error == GLOB_NOMATCH)
		error = 0;
	if (!cnt) {
		if ((flags & GLOB_NOCHECK)
		    || (!error && (flags & GLOB_NOMAGIC) && !has_magic(pat, flags))) {
			tail = &head;
			if (append(&tail, pat, strlen(pat), 0))
				return GLOB_NOSPACE;
			cnt++;
		} else if (!error)
			return GLOB_NOMATCH;
	}

	if (flags & GLOB_APPEND) {
		if (cnt > SIZE_MAX / sizeof(char *) - offs - g->gl_pathc - 1) {
			freelist(&head);
			return GLOB_NOSPACE;
		}
		char **pathv = realloc(g->gl_pathv, (offs + g->gl_pathc + cnt + 1) * sizeof(char *));
		if (!pathv) {
			freelist(&head);
			return GLOB_NOSPACE;
		}
		g->gl_pathv = pathv;
		offs += g->gl_pathc;
	} else {
		if (cnt > SIZE_MAX / sizeof(char *) - offs - 1) {
			freelist(&head);
			return GLOB_NOSPACE;
		}
		g->gl_pathv = malloc((offs + cnt + 1) * sizeof(char *));
		if (!g->gl_pathv) {
			freelist(&head);
			return GLOB_NOSPACE;
		}
		for (i = 0; i < offs; i++)
			g->gl_pathv[i] = NULL;
	}
	for (i = 0, tail = head.next; i < cnt; i++) {
		struct match *next = tail->next;
		g->gl_pathv[offs + i] = tail->name;
		free(tail);
		tail = next;
	}
	g->gl_pathv[offs + i] = NULL;
	g->gl_pathc += cnt;

	if (!(flags & GLOB_NOSORT))
		qsort(g->gl_pathv + offs, cnt, sizeof(char *), sort);

	return error;
}

void globfree(glob_t *g)
{
	size_t i;
	if (!g || !g->gl_pathv) return;
	for (i = 0; i < g->gl_pathc; i++)
		free(g->gl_pathv[g->gl_offs + i]);
	free(g->gl_pathv);
	g->gl_pathc = 0;
	g->gl_pathv = NULL;
}

int glob_pattern_p(const char *pattern, int quote)
{
	if (!pattern)
		return 0;
	return has_magic(pattern, quote ? 0 : GLOB_NOESCAPE);
}

weak_alias(glob, glob64);
weak_alias(globfree, globfree64);
