#include <sys/stat.h>
#include <fcntl.h>

int stat(const char *restrict path, struct stat *restrict buf)
{
	return fstatat(AT_FDCWD, path, buf, 0);
}

#undef stat64
#if _REDIR_TIME64
weak_alias(__stat_time64, stat64);
#else
weak_alias(stat, stat64);
#endif
