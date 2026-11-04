#include <envz.h>
#include <string.h>

char *envz_get(const char *restrict envz, size_t envz_len, const char *restrict name)
{
	char *entry = envz_entry(envz, envz_len, name);
	char *eq;

	if (!entry)
		return 0;
	eq = strchr(entry, '=');
	return eq ? eq + 1 : 0;
}
