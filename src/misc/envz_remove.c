#include <envz.h>

void envz_remove(char **restrict envz, size_t *restrict envz_len, const char *restrict name)
{
	char *entry;

	while ((entry = envz_entry(*envz, *envz_len, name)))
		argz_delete(envz, envz_len, entry);
}
