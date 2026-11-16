#include <errno.h>
#include <sys/landlock.h>
#include "syscall.h"

int landlock_add_rule(int ruleset_fd, enum landlock_rule_type rule_type,
	const void *rule_attr, uint32_t flags)
{
#ifdef SYS_landlock_add_rule
	return syscall(SYS_landlock_add_rule, ruleset_fd, rule_type, rule_attr, flags);
#else
	return __syscall_ret(-ENOSYS);
#endif
}
