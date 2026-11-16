#include <errno.h>
#include <sys/landlock.h>
#include "syscall.h"

int landlock_restrict_self(int ruleset_fd, uint32_t flags)
{
#ifdef SYS_landlock_restrict_self
	return syscall(SYS_landlock_restrict_self, ruleset_fd, flags);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
