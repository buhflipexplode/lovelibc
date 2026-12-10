#define _GNU_SOURCE
#include <utmpx.h>
#include <stddef.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>
#include <unistd.h>
#include "lock.h"

/*
 * File-backed user accounting database (utmpx / utmp):
 *
 * - Reader calls open ut_path read-only (falling back to /var/run/utmp when
 *   UTMPX_FILE does not exist and no custom path was configured via utmpxname).
 * - pututxline() transparently upgrades a read-only descriptor to O_RDWR|O_CREAT
 *   while preserving the logical file offset, then overwrites an existing
 *   matching record in place (or reuses the first EMPTY slot before appending).
 */

#define LEGACY_UTMP_FALLBACK "/var/run/utmp"

static volatile int ut_lock[1];
static int ut_fd = -1;
static int ut_writable;
static int ut_custom;
static char ut_path[PATH_MAX] = UTMPX_FILE;
static struct utmpx ut_res;

static void close_ut_locked(void)
{
	if (ut_fd >= 0) {
		close(ut_fd);
		ut_fd = -1;
		ut_writable = 0;
	}
}

static int read_full(int fd, void *buf, size_t n)
{
	char *p = buf;
	size_t got = 0;
	while (got < n) {
		ssize_t r = read(fd, p + got, n - got);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (r == 0)
			return 0;
		got += (size_t)r;
	}
	return 1;
}

static int write_full(int fd, const void *buf, size_t n)
{
	const char *p = buf;
	size_t put = 0;
	while (put < n) {
		ssize_t w = write(fd, p + put, n - put);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		put += (size_t)w;
	}
	return 0;
}

static int ensure_open_locked(int writable)
{
	if (ut_fd >= 0 && (!writable || ut_writable))
		return 0;

	off_t cur_off = 0;
	if (ut_fd >= 0) {
		cur_off = lseek(ut_fd, 0, SEEK_CUR);
		if (cur_off < 0)
			cur_off = 0;
		close_ut_locked();
	}

	int flags = (writable ? (O_RDWR | O_CREAT) : O_RDONLY) | O_CLOEXEC;
	int fd = open(ut_path, flags, 0644);
	if (fd < 0 && !ut_custom && errno == ENOENT)
		fd = open(LEGACY_UTMP_FALLBACK, flags, 0644);
	if (fd < 0)
		return -1;

	if (cur_off > 0)
		lseek(fd, cur_off, SEEK_SET);
	ut_fd = fd;
	ut_writable = writable ? 1 : 0;
	return 0;
}

static int is_run_type(short t)
{
	return t == RUN_LVL || t == BOOT_TIME || t == NEW_TIME || t == OLD_TIME;
}

static int is_proc_type(short t)
{
	return t == INIT_PROCESS || t == LOGIN_PROCESS || t == USER_PROCESS || t == DEAD_PROCESS;
}

static int id_matches(const struct utmpx *cur, const struct utmpx *id)
{
	if (is_run_type(id->ut_type))
		return cur->ut_type == id->ut_type;
	if (is_proc_type(id->ut_type)) {
		if (!is_proc_type(cur->ut_type))
			return 0;
		if (cur->ut_id[0] && id->ut_id[0])
			return strncmp(cur->ut_id, id->ut_id, sizeof cur->ut_id) == 0;
		if (id->ut_line[0])
			return strncmp(cur->ut_line, id->ut_line, sizeof cur->ut_line) == 0;
	}
	return 0;
}

void endutxent(void)
{
	LOCK(ut_lock);
	close_ut_locked();
	UNLOCK(ut_lock);
}

void setutxent(void)
{
	LOCK(ut_lock);
	if (ut_fd >= 0)
		lseek(ut_fd, 0, SEEK_SET);
	UNLOCK(ut_lock);
}

struct utmpx *getutxent(void)
{
	struct utmpx *ret = NULL;
	LOCK(ut_lock);
	if (ensure_open_locked(0) == 0 && read_full(ut_fd, &ut_res, sizeof ut_res) == 1)
		ret = &ut_res;
	UNLOCK(ut_lock);
	return ret;
}

int getutent_r(struct utmpx *buffer, struct utmpx **result)
{
	if (!buffer || !result) {
		errno = EINVAL;
		return -1;
	}
	*result = NULL;
	LOCK(ut_lock);
	if (ensure_open_locked(0) == 0 && read_full(ut_fd, buffer, sizeof *buffer) == 1)
		*result = buffer;
	UNLOCK(ut_lock);
	if (!*result) {
		errno = ESRCH;
		return -1;
	}
	return 0;
}

struct utmpx *getutxid(const struct utmpx *ut)
{
	struct utmpx *ret = NULL;
	if (!ut) {
		errno = EINVAL;
		return NULL;
	}
	LOCK(ut_lock);
	if (ensure_open_locked(0) == 0) {
		struct utmpx tmp;
		while (read_full(ut_fd, &tmp, sizeof tmp) == 1) {
			if (id_matches(&tmp, ut)) {
				ut_res = tmp;
				ret = &ut_res;
				break;
			}
		}
	}
	UNLOCK(ut_lock);
	return ret;
}

struct utmpx *getutxline(const struct utmpx *ut)
{
	struct utmpx *ret = NULL;
	if (!ut) {
		errno = EINVAL;
		return NULL;
	}
	LOCK(ut_lock);
	if (ensure_open_locked(0) == 0) {
		struct utmpx tmp;
		while (read_full(ut_fd, &tmp, sizeof tmp) == 1) {
			if ((tmp.ut_type == LOGIN_PROCESS || tmp.ut_type == USER_PROCESS) &&
			    strncmp(tmp.ut_line, ut->ut_line, sizeof tmp.ut_line) == 0) {
				ut_res = tmp;
				ret = &ut_res;
				break;
			}
		}
	}
	UNLOCK(ut_lock);
	return ret;
}

struct utmpx *pututxline(const struct utmpx *ut)
{
	struct utmpx *ret = NULL;
	if (!ut) {
		errno = EINVAL;
		return NULL;
	}
	LOCK(ut_lock);
	if (ensure_open_locked(1) == 0) {
		struct utmpx tmp;
		off_t match_off = -1;
		off_t empty_off = -1;
		off_t pos = 0;

		if (lseek(ut_fd, 0, SEEK_SET) >= 0) {
			while (read_full(ut_fd, &tmp, sizeof tmp) == 1) {
				if (tmp.ut_type == EMPTY) {
					if (empty_off < 0)
						empty_off = pos;
				} else if (id_matches(&tmp, ut)) {
					match_off = pos;
					break;
				}
				pos += (off_t)sizeof tmp;
			}
		}

		off_t target_off = match_off >= 0 ? match_off : empty_off;
		int seek_rc = target_off >= 0
			? (lseek(ut_fd, target_off, SEEK_SET) < 0)
			: (lseek(ut_fd, 0, SEEK_END) < 0);
		if (!seek_rc && write_full(ut_fd, ut, sizeof *ut) == 0) {
			ut_res = *ut;
			ret = &ut_res;
		}
	}
	UNLOCK(ut_lock);
	return ret;
}

void updwtmpx(const char *f, const struct utmpx *u)
{
	if (!f || !u)
		return;
	int fd = open(f, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0)
		return;
	write_full(fd, u, sizeof *u);
	close(fd);
}

static int __utmpxname(const char *f)
{
	if (!f || !*f) {
		errno = EINVAL;
		return -1;
	}
	size_t len = strlen(f);
	if (len >= sizeof ut_path) {
		errno = ENAMETOOLONG;
		return -1;
	}
	LOCK(ut_lock);
	close_ut_locked();
	memcpy(ut_path, f, len + 1);
	ut_custom = 1;
	UNLOCK(ut_lock);
	return 0;
}

weak_alias(endutxent, endutent);
weak_alias(setutxent, setutent);
weak_alias(getutxent, getutent);
weak_alias(getutxid, getutid);
weak_alias(getutxline, getutline);
weak_alias(pututxline, pututline);
weak_alias(updwtmpx, updwtmp);
weak_alias(__utmpxname, utmpname);
weak_alias(__utmpxname, utmpxname);

void getutmpx(const struct utmpx *ut, struct utmpx *utx)
{
	if (utx != ut)
		memcpy(utx, ut, sizeof *utx);
}

void getutmp(const struct utmpx *utx, struct utmpx *ut)
{
	if (ut != utx)
		memcpy(ut, utx, sizeof *ut);
}
