#include <stdio.h>
#include <string.h>
#include <mntent.h>
#include <errno.h>
#include <limits.h>

static char *internal_buf;
static size_t internal_bufsize;

/*
 * Non-reentrant getmntent() passes SENTINEL as linebuf so getmntent_r() knows
 * to grow internal_buf dynamically via getline() instead of reading into a
 * fixed caller-provided buffer.
 */
#define SENTINEL ((char *)&internal_buf)

FILE *setmntent(const char *name, const char *mode)
{
	return fopen(name, mode);
}

int endmntent(FILE *f)
{
	if (f)
		fclose(f);
	return 1;
}

/* Decode fstab/mtab backslash-octal escapes (e.g. \040 space, \011 tab, \134 \). */
static char *unescape_ent(char *beg)
{
	char *dest = beg;
	const char *src = beg;
	while (*src) {
		if (*src != '\\') {
			*dest++ = *src++;
			continue;
		}
		if (src[1] == '\\') {
			src += 2;
			*dest++ = '\\';
			continue;
		}
		const char *val = src + 1;
		unsigned char cval = 0;
		for (int i = 0; i < 3 && *val >= '0' && *val <= '7'; i++)
			cval = (unsigned char)((cval << 3) + (*val++ - '0'));
		if (cval) {
			*dest++ = (char)cval;
			src = val;
		} else {
			*dest++ = *src++;
		}
	}
	*dest = 0;
	return beg;
}

struct mntent *getmntent_r(FILE *f, struct mntent *mnt, char *linebuf, int buflen)
{
	int n[8], use_internal = (linebuf == SENTINEL);
	size_t len, i;

	mnt->mnt_freq = 0;
	mnt->mnt_passno = 0;

again:
	do {
		if (use_internal) {
			getline(&internal_buf, &internal_bufsize, f);
			linebuf = internal_buf;
		} else {
			fgets(linebuf, buflen, f);
		}
		if (feof(f) || ferror(f))
			return 0;
		if (!strchr(linebuf, '\n')) {
			fscanf(f, "%*[^\n]%*[\n]");
			errno = ERANGE;
			return 0;
		}

		len = strlen(linebuf);
		if (len > INT_MAX)
			goto again;
		for (i = 0; i < sizeof n / sizeof *n; i++)
			n[i] = (int)len;
		sscanf(linebuf, " %n%*[^ \t\n]%n %n%*[^ \t\n]%n %n%*[^ \t\n]%n %n%*[^ \t\n]%n %d %d",
			n, n + 1, n + 2, n + 3, n + 4, n + 5, n + 6, n + 7,
			&mnt->mnt_freq, &mnt->mnt_passno);
	} while (linebuf[n[0]] == '#' || (size_t)n[1] == len);

	linebuf[n[1]] = 0;
	linebuf[n[3]] = 0;
	linebuf[n[5]] = 0;
	linebuf[n[7]] = 0;

	mnt->mnt_fsname = unescape_ent(linebuf + n[0]);
	mnt->mnt_dir = unescape_ent(linebuf + n[2]);
	mnt->mnt_type = unescape_ent(linebuf + n[4]);
	mnt->mnt_opts = unescape_ent(linebuf + n[6]);

	return mnt;
}

struct mntent *getmntent(FILE *f)
{
	static struct mntent mnt;
	return getmntent_r(f, &mnt, SENTINEL, 0);
}

int addmntent(FILE *f, const struct mntent *mnt)
{
	if (fseek(f, 0, SEEK_END))
		return 1;
	return fprintf(f, "%s\t%s\t%s\t%s\t%d\t%d\n",
		mnt->mnt_fsname, mnt->mnt_dir, mnt->mnt_type, mnt->mnt_opts,
		mnt->mnt_freq, mnt->mnt_passno) < 0;
}

char *hasmntopt(const struct mntent *mnt, const char *opt)
{
	size_t l = strlen(opt);
	char *p = mnt->mnt_opts;
	for (;;) {
		if (!strncmp(p, opt, l) && (!p[l] || p[l] == ',' || p[l] == '='))
			return p;
		p = strchr(p, ',');
		if (!p)
			return 0;
		p++;
	}
}
