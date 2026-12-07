#include <sys/stat.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Legacy versioned __*xstat64 ABI bridges:
 * - x86_64 (LP64): 144-byte struct stat64, _STAT_VER_KERNEL (0) or _STAT_VER_LINUX (1).
 * - i386: 96-byte LFS struct stat64 with 32-bit time_t and trailing 64-bit st_ino,
 *   _STAT_VER_LINUX (3); also backs the unversioned 32-bit stat64/fstat64 aliases.
 * - Other 64-bit Linux ABIs (aarch64, riscv64, loongarch64): 128-byte asm-generic
 *   struct stat64, _STAT_VER_LINUX (0). */
#if defined(__x86_64__) && !defined(__ILP32__)

struct __abi_stat64 {
	uint64_t st_dev;
	uint64_t st_ino;
	uint64_t st_nlink;
	uint32_t st_mode;
	uint32_t st_uid;
	uint32_t st_gid;
	int32_t __pad0;
	uint64_t st_rdev;
	int64_t st_size;
	int64_t st_blksize;
	int64_t st_blocks;
	struct {
		int64_t tv_sec;
		int64_t tv_nsec;
	} st_atim, st_mtim, st_ctim;
	int64_t __reserved[3];
};

typedef char __abi_stat64_chk_size[sizeof(struct __abi_stat64) == 144 ? 1 : -1];
typedef char __abi_stat64_chk_nlink[offsetof(struct __abi_stat64, st_nlink) == 16 ? 1 : -1];
typedef char __abi_stat64_chk_mode[offsetof(struct __abi_stat64, st_mode) == 24 ? 1 : -1];
typedef char __abi_stat64_chk_rdev[offsetof(struct __abi_stat64, st_rdev) == 40 ? 1 : -1];
typedef char __abi_stat64_chk_size_off[offsetof(struct __abi_stat64, st_size) == 48 ? 1 : -1];
typedef char __abi_stat64_chk_blksize[offsetof(struct __abi_stat64, st_blksize) == 56 ? 1 : -1];
typedef char __abi_stat64_chk_blocks[offsetof(struct __abi_stat64, st_blocks) == 64 ? 1 : -1];
typedef char __abi_stat64_chk_atim[offsetof(struct __abi_stat64, st_atim) == 72 ? 1 : -1];
typedef char __abi_stat64_chk_mtim[offsetof(struct __abi_stat64, st_mtim) == 88 ? 1 : -1];
typedef char __abi_stat64_chk_ctim[offsetof(struct __abi_stat64, st_ctim) == 104 ? 1 : -1];
typedef char __abi_stat64_chk_res[offsetof(struct __abi_stat64, __reserved) == 120 ? 1 : -1];

static int valid_stat_ver(int ver)
{
	return ver == 0 || ver == 1;
}

#elif defined(__i386__)

struct __abi_stat64 {
	uint64_t st_dev;
	uint32_t __pad1;
	uint32_t __st_ino;
	uint32_t st_mode;
	uint32_t st_nlink;
	uint32_t st_uid;
	uint32_t st_gid;
	uint64_t st_rdev;
	uint32_t __pad2;
	int64_t st_size;
	int32_t st_blksize;
	int64_t st_blocks;
	struct {
		int32_t tv_sec;
		int32_t tv_nsec;
	} st_atim, st_mtim, st_ctim;
	uint64_t st_ino;
};

typedef char __abi_stat64_chk_size[sizeof(struct __abi_stat64) == 96 ? 1 : -1];
typedef char __abi_stat64_chk_ino32[offsetof(struct __abi_stat64, __st_ino) == 12 ? 1 : -1];
typedef char __abi_stat64_chk_size_off[offsetof(struct __abi_stat64, st_size) == 44 ? 1 : -1];
typedef char __abi_stat64_chk_blocks[offsetof(struct __abi_stat64, st_blocks) == 56 ? 1 : -1];
typedef char __abi_stat64_chk_atim[offsetof(struct __abi_stat64, st_atim) == 64 ? 1 : -1];
typedef char __abi_stat64_chk_ino64[offsetof(struct __abi_stat64, st_ino) == 88 ? 1 : -1];

static int valid_stat_ver(int ver)
{
	return ver == 3;
}

#else

struct __abi_stat64 {
	uint64_t st_dev;
	uint64_t st_ino;
	uint32_t st_mode;
	uint32_t st_nlink;
	uint32_t st_uid;
	uint32_t st_gid;
	uint64_t st_rdev;
	uint64_t __pad1;
	int64_t st_size;
	int32_t st_blksize;
	int32_t __pad2;
	int64_t st_blocks;
	struct {
		int64_t tv_sec;
		int64_t tv_nsec;
	} st_atim, st_mtim, st_ctim;
	int32_t __reserved[2];
};

typedef char __abi_stat64_chk_size[sizeof(struct __abi_stat64) == 128 ? 1 : -1];
typedef char __abi_stat64_chk_mode[offsetof(struct __abi_stat64, st_mode) == 16 ? 1 : -1];
typedef char __abi_stat64_chk_rdev[offsetof(struct __abi_stat64, st_rdev) == 32 ? 1 : -1];
typedef char __abi_stat64_chk_size_off[offsetof(struct __abi_stat64, st_size) == 48 ? 1 : -1];
typedef char __abi_stat64_chk_blksize[offsetof(struct __abi_stat64, st_blksize) == 56 ? 1 : -1];
typedef char __abi_stat64_chk_blocks[offsetof(struct __abi_stat64, st_blocks) == 64 ? 1 : -1];
typedef char __abi_stat64_chk_atim[offsetof(struct __abi_stat64, st_atim) == 72 ? 1 : -1];
typedef char __abi_stat64_chk_res[offsetof(struct __abi_stat64, __reserved) == 120 ? 1 : -1];

static int valid_stat_ver(int ver)
{
	return ver == 0;
}

#endif

static int write_stat64(struct __abi_stat64 *buf, const struct stat *st)
{
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	memset(buf, 0, sizeof *buf);
	buf->st_dev = (uint64_t)st->st_dev;
	buf->st_ino = (uint64_t)st->st_ino;
#if defined(__i386__)
	buf->__st_ino = (uint32_t)st->st_ino;
#endif
	buf->st_mode = (uint32_t)st->st_mode;
#if defined(__x86_64__) && !defined(__ILP32__)
	buf->st_nlink = (uint64_t)st->st_nlink;
	buf->st_blksize = (int64_t)st->st_blksize;
#else
	buf->st_nlink = (uint32_t)st->st_nlink;
	buf->st_blksize = (int32_t)st->st_blksize;
#endif
	buf->st_uid = (uint32_t)st->st_uid;
	buf->st_gid = (uint32_t)st->st_gid;
	buf->st_rdev = (uint64_t)st->st_rdev;
	buf->st_size = (int64_t)st->st_size;
	buf->st_blocks = (int64_t)st->st_blocks;
	buf->st_atim.tv_sec = st->st_atim.tv_sec;
	buf->st_atim.tv_nsec = st->st_atim.tv_nsec;
	buf->st_mtim.tv_sec = st->st_mtim.tv_sec;
	buf->st_mtim.tv_nsec = st->st_mtim.tv_nsec;
	buf->st_ctim.tv_sec = st->st_ctim.tv_sec;
	buf->st_ctim.tv_nsec = st->st_ctim.tv_nsec;
	return 0;
}

int __xstat64(int ver, const char *path, struct __abi_stat64 *buf)
{
	struct stat st;
	if (!valid_stat_ver(ver)) {
		errno = EINVAL;
		return -1;
	}
	if (stat(path, &st) < 0)
		return -1;
	return write_stat64(buf, &st);
}

int __lxstat64(int ver, const char *path, struct __abi_stat64 *buf)
{
	struct stat st;
	if (!valid_stat_ver(ver)) {
		errno = EINVAL;
		return -1;
	}
	if (lstat(path, &st) < 0)
		return -1;
	return write_stat64(buf, &st);
}

int __fxstat64(int ver, int fd, struct __abi_stat64 *buf)
{
	struct stat st;
	if (!valid_stat_ver(ver)) {
		errno = EINVAL;
		return -1;
	}
	if (fstat(fd, &st) < 0)
		return -1;
	return write_stat64(buf, &st);
}

int __fxstatat64(int ver, int dirfd, const char *path, struct __abi_stat64 *buf, int flags)
{
	struct stat st;
	if (!valid_stat_ver(ver)) {
		errno = EINVAL;
		return -1;
	}
	if (fstatat(dirfd, path, &st, flags) < 0)
		return -1;
	return write_stat64(buf, &st);
}

#ifdef __i386__
/* Unversioned 32-bit LFS time32 entry points (stat64/lstat64/fstat64/fstatat64)
 * share the 96-byte struct __abi_stat64 layout without a version parameter. */
int __t32_stat64(const char *path, struct __abi_stat64 *buf)
{
	struct stat st;
	if (stat(path, &st) < 0)
		return -1;
	return write_stat64(buf, &st);
}

int __t32_lstat64(const char *path, struct __abi_stat64 *buf)
{
	struct stat st;
	if (lstat(path, &st) < 0)
		return -1;
	return write_stat64(buf, &st);
}

int __t32_fstat64(int fd, struct __abi_stat64 *buf)
{
	struct stat st;
	if (fstat(fd, &st) < 0)
		return -1;
	return write_stat64(buf, &st);
}

int __t32_fstatat64(int dirfd, const char *path, struct __abi_stat64 *buf, int flags)
{
	struct stat st;
	if (fstatat(dirfd, path, &st, flags) < 0)
		return -1;
	return write_stat64(buf, &st);
}

#undef stat64
#undef lstat64
#undef fstat64
#undef fstatat64
weak_alias(__t32_stat64, stat64);
weak_alias(__t32_lstat64, lstat64);
weak_alias(__t32_fstat64, fstat64);
weak_alias(__t32_fstatat64, fstatat64);
#endif
