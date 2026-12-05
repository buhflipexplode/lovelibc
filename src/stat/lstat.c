#include <sys/stat.h>
#include <fcntl.h>

int __lstat(const char *restrict path, struct stat *restrict buf)
{
	return fstatat(AT_FDCWD, path, buf, AT_SYMLINK_NOFOLLOW);
}

weak_alias(__lstat, lstat);
#ifndef __i386__
#undef lstat64
weak_alias(__lstat, lstat64);
#endif
