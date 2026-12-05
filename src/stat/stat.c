#include <sys/stat.h>
#include <fcntl.h>

int __stat(const char *restrict path, struct stat *restrict buf)
{
	return fstatat(AT_FDCWD, path, buf, 0);
}

weak_alias(__stat, stat);
#ifndef __i386__
#undef stat64
weak_alias(__stat, stat64);
#endif
