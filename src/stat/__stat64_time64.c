#if defined(__i386__)

#include <sys/stat.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* 32-bit x86 64-bit-time stat ABI (__*stat64_time64): 108 bytes total because
 * i386 aligns int64_t/uint64_t fields to 4 bytes rather than 8 bytes, placing
 * st_blocks at offset 52 and three 16-byte padded timestamps starting at 60. */
struct __abi_stat64_time64 {
	uint64_t st_dev;
	uint64_t st_ino;
	uint32_t st_mode;
	uint32_t st_nlink;
	uint32_t st_uid;
	uint32_t st_gid;
	uint64_t st_rdev;
	int64_t st_size;
	int32_t st_blksize;
	int64_t st_blocks;
	struct {
		int64_t tv_sec;
		int32_t tv_nsec;
		int32_t __pad;
	} st_atim, st_mtim, st_ctim;
};

typedef char __abi_s64t64_chk_size[sizeof(struct __abi_stat64_time64) == 108 ? 1 : -1];
typedef char __abi_s64t64_chk_dev[offsetof(struct __abi_stat64_time64, st_dev) == 0 ? 1 : -1];
typedef char __abi_s64t64_chk_ino[offsetof(struct __abi_stat64_time64, st_ino) == 8 ? 1 : -1];
typedef char __abi_s64t64_chk_mode[offsetof(struct __abi_stat64_time64, st_mode) == 16 ? 1 : -1];
typedef char __abi_s64t64_chk_nlink[offsetof(struct __abi_stat64_time64, st_nlink) == 20 ? 1 : -1];
typedef char __abi_s64t64_chk_uid[offsetof(struct __abi_stat64_time64, st_uid) == 24 ? 1 : -1];
typedef char __abi_s64t64_chk_gid[offsetof(struct __abi_stat64_time64, st_gid) == 28 ? 1 : -1];
typedef char __abi_s64t64_chk_rdev[offsetof(struct __abi_stat64_time64, st_rdev) == 32 ? 1 : -1];
typedef char __abi_s64t64_chk_size_off[offsetof(struct __abi_stat64_time64, st_size) == 40 ? 1 : -1];
typedef char __abi_s64t64_chk_blksize[offsetof(struct __abi_stat64_time64, st_blksize) == 48 ? 1 : -1];
typedef char __abi_s64t64_chk_blocks[offsetof(struct __abi_stat64_time64, st_blocks) == 52 ? 1 : -1];
typedef char __abi_s64t64_chk_atim[offsetof(struct __abi_stat64_time64, st_atim) == 60 ? 1 : -1];
typedef char __abi_s64t64_chk_mtim[offsetof(struct __abi_stat64_time64, st_mtim) == 76 ? 1 : -1];
typedef char __abi_s64t64_chk_ctim[offsetof(struct __abi_stat64_time64, st_ctim) == 92 ? 1 : -1];

static int write_stat64_time64(int r, struct __abi_stat64_time64 *buf, const struct stat *st)
{
	if (r < 0)
		return -1;
	memset(buf, 0, sizeof *buf);
	buf->st_dev = (uint64_t)st->st_dev;
	buf->st_ino = (uint64_t)st->st_ino;
	buf->st_mode = (uint32_t)st->st_mode;
	buf->st_nlink = (uint32_t)st->st_nlink;
	buf->st_uid = (uint32_t)st->st_uid;
	buf->st_gid = (uint32_t)st->st_gid;
	buf->st_rdev = (uint64_t)st->st_rdev;
	buf->st_size = (int64_t)st->st_size;
	buf->st_blksize = (int32_t)st->st_blksize;
	buf->st_blocks = (int64_t)st->st_blocks;
	buf->st_atim.tv_sec = (int64_t)st->st_atim.tv_sec;
	buf->st_atim.tv_nsec = (int32_t)st->st_atim.tv_nsec;
	buf->st_mtim.tv_sec = (int64_t)st->st_mtim.tv_sec;
	buf->st_mtim.tv_nsec = (int32_t)st->st_mtim.tv_nsec;
	buf->st_ctim.tv_sec = (int64_t)st->st_ctim.tv_sec;
	buf->st_ctim.tv_nsec = (int32_t)st->st_ctim.tv_nsec;
	return 0;
}

int __stat64_time64(const char *restrict path, struct __abi_stat64_time64 *restrict buf)
{
	struct stat st;
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	return write_stat64_time64(stat(path, &st), buf, &st);
}

int __fstat64_time64(int fd, struct __abi_stat64_time64 *buf)
{
	struct stat st;
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	return write_stat64_time64(fstat(fd, &st), buf, &st);
}

int __lstat64_time64(const char *restrict path, struct __abi_stat64_time64 *restrict buf)
{
	struct stat st;
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	return write_stat64_time64(lstat(path, &st), buf, &st);
}

int __fstatat64_time64(int dirfd, const char *restrict path, struct __abi_stat64_time64 *restrict buf, int flags)
{
	struct stat st;
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	return write_stat64_time64(fstatat(dirfd, path, &st, flags), buf, &st);
}

#endif
