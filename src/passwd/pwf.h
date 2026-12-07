#ifndef PWF_H
#define PWF_H

#include <pwd.h>
#include <grp.h>
#include <shadow.h>
#include <stdio.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

hidden int __getpwent_a(FILE *f, struct passwd *pw, char **line, size_t *size, struct passwd **res);
hidden int __getpw_a(const char *name, uid_t uid, struct passwd *pw, char **buf, size_t *size, struct passwd **res);
hidden int __getgrent_a(FILE *f, struct group *gr, char **line, size_t *size, char ***mem, size_t *nmem, struct group **res);
hidden int __getgr_a(const char *name, gid_t gid, struct group *gr, char **buf, size_t *size, char ***mem, size_t *nmem, struct group **res);
hidden int __parsespent(char *s, struct spwd *sp);

/*
 * Read one newline-terminated record from f into caller buffer [buf, buf+size).
 * On buffer exhaustion, rewinds seekable streams to the start of the line (or
 * pushes back the lookahead byte on pipes) and returns ERANGE.
 */
static inline int pwf_read_bounded_line(FILE *f, char *buf, size_t size, int keep_nl)
{
	int maxread = size > (size_t)INT_MAX ? INT_MAX : (int)size;
	int saved_errno = errno;
	long pos = ftell(f);
	if (pos < 0)
		errno = saved_errno;

	if (!fgets(buf, maxread, f))
		return ferror(f) ? (errno ? errno : EIO) : ENOENT;

	size_t k = strlen(buf);
	if (k == 0)
		return ENOENT;

	if (buf[k - 1] == '\n') {
		if (!keep_nl)
			buf[k - 1] = '\0';
		return 0;
	}

	int nextc = getc(f);
	if (nextc != EOF || (keep_nl && k + 1 >= size)) {
		if (pos >= 0)
			fseek(f, pos, SEEK_SET);
		else if (nextc != EOF)
			ungetc(nextc, f);
		return ERANGE;
	}

	if (keep_nl) {
		buf[k] = '\n';
		buf[k + 1] = '\0';
	}
	return 0;
}

#endif
