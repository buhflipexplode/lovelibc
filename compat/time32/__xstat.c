#include "time32.h"
#include <sys/stat.h>
#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __i386__

/* Non-LFS 32-bit x86 struct stat ABI (88 bytes, 32-bit st_ino/st_size/time_t).
 * Used by both unversioned 32-bit stat/fstat compatibility aliases (__abi32_*)
 * and versioned __*xstat(3, ...) calls; files >= 2 GiB report EOVERFLOW. */
struct __abi_stat32 {
	uint64_t st_dev;
	uint16_t __pad1;
	uint16_t __pad1_hi;
	uint32_t st_ino;
	uint32_t st_mode;
	uint32_t st_nlink;
	uint32_t st_uid;
	uint32_t st_gid;
	uint64_t st_rdev;
	uint16_t __pad2;
	uint16_t __pad2_hi;
	int32_t st_size;
	int32_t st_blksize;
	int32_t st_blocks;
	struct {
		int32_t tv_sec;
		int32_t tv_nsec;
	} st_atim, st_mtim, st_ctim;
	uint32_t __unused4;
	uint32_t __unused5;
};

typedef char __abi_stat32_chk_size[sizeof(struct __abi_stat32) == 88 ? 1 : -1];
typedef char __abi_stat32_chk_ino[offsetof(struct __abi_stat32, st_ino) == 12 ? 1 : -1];
typedef char __abi_stat32_chk_mode[offsetof(struct __abi_stat32, st_mode) == 16 ? 1 : -1];
typedef char __abi_stat32_chk_size_off[offsetof(struct __abi_stat32, st_size) == 44 ? 1 : -1];
typedef char __abi_stat32_chk_blksize[offsetof(struct __abi_stat32, st_blksize) == 48 ? 1 : -1];
typedef char __abi_stat32_chk_blocks[offsetof(struct __abi_stat32, st_blocks) == 52 ? 1 : -1];
typedef char __abi_stat32_chk_atim[offsetof(struct __abi_stat32, st_atim) == 56 ? 1 : -1];
typedef char __abi_stat32_chk_mtim[offsetof(struct __abi_stat32, st_mtim) == 64 ? 1 : -1];
typedef char __abi_stat32_chk_ctim[offsetof(struct __abi_stat32, st_ctim) == 72 ? 1 : -1];

static int write_stat32(struct __abi_stat32 *buf, const struct stat *st)
{
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	if (st->st_size > INT32_MAX || st->st_blocks > INT32_MAX) {
		errno = EOVERFLOW;
		return -1;
	}
	memset(buf, 0, sizeof *buf);
	buf->st_dev = (uint64_t)st->st_dev;
	buf->st_ino = (uint32_t)st->st_ino;
	buf->st_mode = (uint32_t)st->st_mode;
	buf->st_nlink = (uint32_t)st->st_nlink;
	buf->st_uid = (uint32_t)st->st_uid;
	buf->st_gid = (uint32_t)st->st_gid;
	buf->st_rdev = (uint64_t)st->st_rdev;
	buf->st_size = (int32_t)st->st_size;
	buf->st_blksize = (int32_t)st->st_blksize;
	buf->st_blocks = (int32_t)st->st_blocks;
	buf->st_atim.tv_sec = (int32_t)st->st_atim.tv_sec;
	buf->st_atim.tv_nsec = (int32_t)st->st_atim.tv_nsec;
	buf->st_mtim.tv_sec = (int32_t)st->st_mtim.tv_sec;
	buf->st_mtim.tv_nsec = (int32_t)st->st_mtim.tv_nsec;
	buf->st_ctim.tv_sec = (int32_t)st->st_ctim.tv_sec;
	buf->st_ctim.tv_nsec = (int32_t)st->st_ctim.tv_nsec;
	return 0;
}

int __abi32_fstat(int fd, struct __abi_stat32 *buf)
{
	struct stat st;
	if (fstat(fd, &st) < 0)
		return -1;
	return write_stat32(buf, &st);
}

int __abi32_fstatat(int fd, const char *path, struct __abi_stat32 *buf, int flag)
{
	struct stat st;
	if (fstatat(fd, path, &st, flag) < 0)
		return -1;
	return write_stat32(buf, &st);
}

int __abi32_lstat(const char *path, struct __abi_stat32 *buf)
{
	struct stat st;
	if (lstat(path, &st) < 0)
		return -1;
	return write_stat32(buf, &st);
}

int __abi32_stat(const char *path, struct __abi_stat32 *buf)
{
	struct stat st;
	if (stat(path, &st) < 0)
		return -1;
	return write_stat32(buf, &st);
}

int __fxstat(int ver, int fd, struct __abi_stat32 *buf)
{
	if (ver != 3) {
		errno = EINVAL;
		return -1;
	}
	return __abi32_fstat(fd, buf);
}

int __fxstatat(int ver, int fd, const char *path, struct __abi_stat32 *buf, int flag)
{
	if (ver != 3) {
		errno = EINVAL;
		return -1;
	}
	return __abi32_fstatat(fd, path, buf, flag);
}

int __lxstat(int ver, const char *path, struct __abi_stat32 *buf)
{
	if (ver != 3) {
		errno = EINVAL;
		return -1;
	}
	return __abi32_lstat(path, buf);
}

int __xstat(int ver, const char *path, struct __abi_stat32 *buf)
{
	if (ver != 3) {
		errno = EINVAL;
		return -1;
	}
	return __abi32_stat(path, buf);
}

#else

struct stat32;

int __fxstat(int ver, int fd, struct stat32 *buf)
{
	return __fstat_time32(fd, buf);
}

int __fxstatat(int ver, int fd, const char *path, struct stat32 *buf, int flag)
{
	return __fstatat_time32(fd, path, buf, flag);
}

int __lxstat(int ver, const char *path, struct stat32 *buf)
{
	return __lstat_time32(path, buf);
}

int __xstat(int ver, const char *path, struct stat32 *buf)
{
	return __stat_time32(path, buf);
}

#endif
