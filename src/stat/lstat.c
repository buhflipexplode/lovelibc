#include <sys/stat.h>
#include <fcntl.h>

int lstat(const char *restrict path, struct stat *restrict buf)
{
	return fstatat(AT_FDCWD, path, buf, AT_SYMLINK_NOFOLLOW);
}

#undef lstat64
#if _REDIR_TIME64
weak_alias(__lstat_time64, lstat64);
#else
weak_alias(lstat, lstat64);
#endif
