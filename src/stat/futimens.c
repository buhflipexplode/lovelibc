#include <sys/stat.h>

int futimens(int fd, const struct timespec times[2])
{
	return utimensat(fd, 0, times, 0);
}

#if _REDIR_TIME64
extern __typeof(futimens) __futimens64 __attribute__((__weak__, __alias__("__futimens_time64")));
#endif
