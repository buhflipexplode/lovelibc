#include <envz.h>
#include <string.h>

char *envz_entry(const char *restrict envz, size_t envz_len, const char *restrict name)
{
	const char *eq;
	size_t klen;
	const char *end = envz + envz_len;
	char *entry = 0;

	if (!envz || !envz_len || !name)
		return 0;

	eq = strchr(name, '=');
	klen = eq ? (size_t)(eq - name) : strlen(name);

	while ((entry = argz_next(envz, envz_len, entry))) {
		size_t rem = (size_t)(end - entry);
		if (rem > klen && memcmp(entry, name, klen) == 0
		 && (entry[klen] == '\0' || entry[klen] == '='))
			return entry;
	}
	return 0;
}
