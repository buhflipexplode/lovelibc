#include <envz.h>
#include <string.h>

void envz_strip(char **restrict envz, size_t *restrict envz_len)
{
	char *entry = *envz;

	while (entry && *envz_len > 0) {
		if (!strchr(entry, '=')) {
			size_t off = (size_t)(entry - *envz);
			argz_delete(envz, envz_len, entry);
			entry = (*envz && off < *envz_len) ? *envz + off : 0;
		} else {
			entry = argz_next(*envz, *envz_len, entry);
		}
	}
}
