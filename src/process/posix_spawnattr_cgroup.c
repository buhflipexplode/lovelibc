#define _GNU_SOURCE
#include <spawn.h>
#include <errno.h>

int posix_spawnattr_setcgroup_np(posix_spawnattr_t *attr, int cgroup)
{
	if (!attr) return EINVAL;
	attr->__cgroup = cgroup;
	return 0;
}

int posix_spawnattr_getcgroup_np(const posix_spawnattr_t *restrict attr, int *restrict cgroup)
{
	if (!attr || !cgroup) return EINVAL;
	*cgroup = attr->__cgroup;
	return 0;
}
