#define _GNU_SOURCE
#include <stdlib.h>
#include <unistd.h>

int group_member(gid_t gid)
{
	gid_t stack_buf[64];
	gid_t *groups = stack_buf;
	int n, i, found = 0;

	if (gid == getgid() || gid == getegid())
		return 1;

	n = getgroups(0, 0);
	if (n <= 0)
		return 0;

	if ((size_t)n > sizeof stack_buf / sizeof stack_buf[0]) {
		groups = calloc((size_t)n, sizeof *groups);
		if (!groups)
			return 0;
	}

	n = getgroups(n, groups);
	for (i = 0; i < n; i++) {
		if (groups[i] == gid) {
			found = 1;
			break;
		}
	}

	if (groups != stack_buf)
		free(groups);
	return found;
}
