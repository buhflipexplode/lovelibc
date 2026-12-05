#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/sendfile.h>
#include <sys/uio.h>
#include <unistd.h>

#ifdef __i386__

int __abi32_ftruncate(int fd, int32_t length)
{
	return ftruncate(fd, (off_t)length);
}

int __abi32_truncate(const char *path, int32_t length)
{
	return truncate(path, (off_t)length);
}

int32_t __abi32_lseek(int fd, int32_t offset, int whence)
{
	off_t r = lseek(fd, (off_t)offset, whence);
	if (r < 0)
		return -1;
	if (r > INT32_MAX) {
		errno = EOVERFLOW;
		return -1;
	}
	return (int32_t)r;
}

void *__abi32_mmap(void *start, size_t len, int prot, int flags, int fd, int32_t offset)
{
	return mmap(start, len, prot, flags, fd, (off_t)offset);
}

ssize_t __abi32_pread(int fd, void *buf, size_t count, int32_t offset)
{
	return pread(fd, buf, count, (off_t)offset);
}

ssize_t __abi32_pwrite(int fd, const void *buf, size_t count, int32_t offset)
{
	return pwrite(fd, buf, count, (off_t)offset);
}

int __abi32_fseeko(FILE *f, int32_t offset, int whence)
{
	return fseeko(f, (off_t)offset, whence);
}

int32_t __abi32_ftello(FILE *f)
{
	off_t r = ftello(f);
	if (r < 0)
		return -1;
	if (r > INT32_MAX) {
		errno = EOVERFLOW;
		return -1;
	}
	return (int32_t)r;
}

int __abi32_lockf(int fd, int op, int32_t size)
{
	return lockf(fd, op, (off_t)size);
}

int __abi32_posix_fadvise(int fd, int32_t offset, int32_t len, int advice)
{
	return posix_fadvise(fd, (off_t)offset, (off_t)len, advice);
}

int __abi32_posix_fallocate(int fd, int32_t offset, int32_t len)
{
	return posix_fallocate(fd, (off_t)offset, (off_t)len);
}

int __abi32_fallocate(int fd, int mode, int32_t offset, int32_t len)
{
	return fallocate(fd, mode, (off_t)offset, (off_t)len);
}

ssize_t __abi32_sendfile(int out_fd, int in_fd, int32_t *ofs, size_t count)
{
	off_t tmp;
	ssize_t r;
	if (!ofs)
		return sendfile(out_fd, in_fd, NULL, count);
	tmp = (off_t)*ofs;
	r = sendfile(out_fd, in_fd, &tmp, count);
	if (r < 0)
		return -1;
	if (tmp > INT32_MAX) {
		errno = EOVERFLOW;
		return -1;
	}
	*ofs = (int32_t)tmp;
	return r;
}

ssize_t __abi32_preadv(int fd, const struct iovec *iov, int iovcnt, int32_t offset)
{
	return preadv(fd, iov, iovcnt, (off_t)offset);
}

ssize_t __abi32_pwritev(int fd, const struct iovec *iov, int iovcnt, int32_t offset)
{
	return pwritev(fd, iov, iovcnt, (off_t)offset);
}

#else

typedef int __off32_abi_unused;

#endif
