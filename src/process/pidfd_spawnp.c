#define _GNU_SOURCE
#include <errno.h>
#include <spawn.h>
#include <unistd.h>
#include "fdop.h"

int pidfd_spawnp(int *restrict pidfd, const char *restrict file,
	const posix_spawn_file_actions_t *restrict fa,
	const posix_spawnattr_t *restrict attr,
	char *const argv[restrict], char *const envp[restrict])
{
	if (!pidfd) return EINVAL;
	posix_spawnattr_t spawnp_attr = { 0 };
	if (attr) spawnp_attr = *attr;
	spawnp_attr.__fn = (void *)__execvpe;
	return __posix_spawnx(0, pidfd, file, fa, &spawnp_attr, argv, envp);
}
