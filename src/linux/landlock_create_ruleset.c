#include <errno.h>
#include <sys/landlock.h>
#include "syscall.h"

int landlock_create_ruleset(const struct landlock_ruleset_attr *attr,
	size_t size, uint32_t flags)
{
#ifdef SYS_landlock_create_ruleset
	return syscall(SYS_landlock_create_ruleset, attr, size, flags);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
