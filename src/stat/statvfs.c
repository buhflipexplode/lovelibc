#include <sys/statvfs.h>
#include <sys/statfs.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include "syscall.h"

static int __statfs(const char *path, struct statfs *buf)
{
	*buf = (struct statfs){0};
#ifdef SYS_statfs64
	return syscall(SYS_statfs64, path, sizeof *buf, buf);
#else
	return syscall(SYS_statfs, path, buf);
#endif
}

static int __fstatfs(int fd, struct statfs *buf)
{
	*buf = (struct statfs){0};
#ifdef SYS_fstatfs64
	return syscall(SYS_fstatfs64, fd, sizeof *buf, buf);
#else
	return syscall(SYS_fstatfs, fd, buf);
#endif
}

weak_alias(__statfs, statfs);
weak_alias(__fstatfs, fstatfs);

static void fixup(struct statvfs *out, const struct statfs *in)
{
	*out = (struct statvfs){0};
	out->f_bsize = in->f_bsize;
	out->f_frsize = in->f_frsize ? in->f_frsize : in->f_bsize;
	out->f_blocks = in->f_blocks;
	out->f_bfree = in->f_bfree;
	out->f_bavail = in->f_bavail;
	out->f_files = in->f_files;
	out->f_ffree = in->f_ffree;
	out->f_favail = in->f_ffree;
	out->f_fsid = in->f_fsid.__val[0];
	out->f_flag = in->f_flags;
	out->f_namemax = in->f_namelen;
	out->f_type = in->f_type;
}

int statvfs(const char *restrict path, struct statvfs *restrict buf)
{
	struct statfs kbuf;
	if (__statfs(path, &kbuf)<0) return -1;
	fixup(buf, &kbuf);
	return 0;
}

int fstatvfs(int fd, struct statvfs *buf)
{
	struct statfs kbuf;
	if (__fstatfs(fd, &kbuf)<0) return -1;
	fixup(buf, &kbuf);
	return 0;
}

#undef statfs64
#undef fstatfs64
#undef statvfs64
#undef fstatvfs64
weak_alias(__statfs, statfs64);
weak_alias(__fstatfs, fstatfs64);
weak_alias(statvfs, statvfs64);
weak_alias(fstatvfs, fstatvfs64);

#ifdef __i386__

/* Non-LFS 32-bit x86 statfs (64 bytes) and statvfs (72 bytes) ABIs with
 * 32-bit block/inode counters; 64-bit kernel counts saturate to UINT32_MAX. */
struct __abi_statfs32 {
	int32_t f_type;
	int32_t f_bsize;
	uint32_t f_blocks;
	uint32_t f_bfree;
	uint32_t f_bavail;
	uint32_t f_files;
	uint32_t f_ffree;
	int __f_fsid[2];
	int32_t f_namelen;
	int32_t f_frsize;
	int32_t f_flags;
	int32_t f_spare[4];
};

typedef char __abi_statfs32_chk_size[sizeof(struct __abi_statfs32) == 64 ? 1 : -1];
typedef char __abi_statfs32_chk_bsize[offsetof(struct __abi_statfs32, f_bsize) == 4 ? 1 : -1];
typedef char __abi_statfs32_chk_blocks[offsetof(struct __abi_statfs32, f_blocks) == 8 ? 1 : -1];
typedef char __abi_statfs32_chk_fsid[offsetof(struct __abi_statfs32, __f_fsid) == 28 ? 1 : -1];
typedef char __abi_statfs32_chk_namelen[offsetof(struct __abi_statfs32, f_namelen) == 36 ? 1 : -1];
typedef char __abi_statfs32_chk_flags[offsetof(struct __abi_statfs32, f_flags) == 44 ? 1 : -1];

struct __abi_statvfs32 {
	uint32_t f_bsize;
	uint32_t f_frsize;
	uint32_t f_blocks;
	uint32_t f_bfree;
	uint32_t f_bavail;
	uint32_t f_files;
	uint32_t f_ffree;
	uint32_t f_favail;
	uint32_t f_fsid;
	int32_t __f_unused;
	uint32_t f_flag;
	uint32_t f_namemax;
	int32_t __f_spare[6];
};

typedef char __abi_statvfs32_chk_size[sizeof(struct __abi_statvfs32) == 72 ? 1 : -1];
typedef char __abi_statvfs32_chk_frsize[offsetof(struct __abi_statvfs32, f_frsize) == 4 ? 1 : -1];
typedef char __abi_statvfs32_chk_blocks[offsetof(struct __abi_statvfs32, f_blocks) == 8 ? 1 : -1];
typedef char __abi_statvfs32_chk_files[offsetof(struct __abi_statvfs32, f_files) == 20 ? 1 : -1];
typedef char __abi_statvfs32_chk_fsid[offsetof(struct __abi_statvfs32, f_fsid) == 32 ? 1 : -1];
typedef char __abi_statvfs32_chk_flag[offsetof(struct __abi_statvfs32, f_flag) == 40 ? 1 : -1];
typedef char __abi_statvfs32_chk_namemax[offsetof(struct __abi_statvfs32, f_namemax) == 44 ? 1 : -1];

static uint32_t clamp_u32(uint64_t v)
{
	return v > 0xffffffffULL ? 0xffffffffU : (uint32_t)v;
}

static void write_statfs32(struct __abi_statfs32 *out, const struct statfs *in)
{
	*out = (struct __abi_statfs32){0};
	out->f_type = (int32_t)in->f_type;
	out->f_bsize = (int32_t)in->f_bsize;
	out->f_blocks = clamp_u32(in->f_blocks);
	out->f_bfree = clamp_u32(in->f_bfree);
	out->f_bavail = clamp_u32(in->f_bavail);
	out->f_files = clamp_u32(in->f_files);
	out->f_ffree = clamp_u32(in->f_ffree);
	out->__f_fsid[0] = in->f_fsid.__val[0];
	out->__f_fsid[1] = in->f_fsid.__val[1];
	out->f_namelen = (int32_t)in->f_namelen;
	out->f_frsize = (int32_t)in->f_frsize;
	out->f_flags = (int32_t)in->f_flags;
}

static void write_statvfs32(struct __abi_statvfs32 *out, const struct statfs *in)
{
	*out = (struct __abi_statvfs32){0};
	out->f_bsize = (uint32_t)in->f_bsize;
	out->f_frsize = (uint32_t)(in->f_frsize ? in->f_frsize : in->f_bsize);
	out->f_blocks = clamp_u32(in->f_blocks);
	out->f_bfree = clamp_u32(in->f_bfree);
	out->f_bavail = clamp_u32(in->f_bavail);
	out->f_files = clamp_u32(in->f_files);
	out->f_ffree = clamp_u32(in->f_ffree);
	out->f_favail = clamp_u32(in->f_ffree);
	out->f_fsid = (uint32_t)in->f_fsid.__val[0];
	out->f_flag = (uint32_t)in->f_flags;
	out->f_namemax = (uint32_t)in->f_namelen;
}

int __abi32_statfs(const char *path, struct __abi_statfs32 *buf)
{
	struct statfs kbuf;
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	if (__statfs(path, &kbuf) < 0)
		return -1;
	write_statfs32(buf, &kbuf);
	return 0;
}

int __abi32_fstatfs(int fd, struct __abi_statfs32 *buf)
{
	struct statfs kbuf;
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	if (__fstatfs(fd, &kbuf) < 0)
		return -1;
	write_statfs32(buf, &kbuf);
	return 0;
}

int __abi32_statvfs(const char *restrict path, struct __abi_statvfs32 *restrict buf)
{
	struct statfs kbuf;
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	if (__statfs(path, &kbuf) < 0)
		return -1;
	write_statvfs32(buf, &kbuf);
	return 0;
}

int __abi32_fstatvfs(int fd, struct __abi_statvfs32 *buf)
{
	struct statfs kbuf;
	if (!buf) {
		errno = EFAULT;
		return -1;
	}
	if (__fstatfs(fd, &kbuf) < 0)
		return -1;
	write_statvfs32(buf, &kbuf);
	return 0;
}

#endif
