#include <envz.h>

error_t envz_merge(char **restrict envz, size_t *restrict envz_len,
	const char *restrict envz2, size_t envz2_len, int override)
{
	char *entry = 0;

	if (!envz2 || envz2_len == 0)
		return 0;

	while ((entry = argz_next(envz2, envz2_len, entry))) {
		char *existing = envz_entry(*envz, *envz_len, entry);
		if (existing) {
			if (!override)
				continue;
			argz_delete(envz, envz_len, existing);
		}
		error_t err = argz_add(envz, envz_len, entry);
		if (err)
			return err;
	}
	return 0;
}
