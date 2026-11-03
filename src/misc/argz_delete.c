#include <argz.h>
#include <stdlib.h>
#include <string.h>

void argz_delete(char **restrict argz, size_t *restrict argz_len, char *restrict entry)
{
	size_t rem, len;

	if (!entry || !argz || !argz_len || !*argz || !*argz_len)
		return;
	if (entry < *argz || entry >= *argz + *argz_len)
		return;

	rem = (size_t)((*argz + *argz_len) - entry);
	len = strnlen(entry, rem);
	if (len < rem)
		len++;

	memmove(entry, entry + len, rem - len);
	*argz_len -= len;

	if (*argz_len == 0) {
		free(*argz);
		*argz = 0;
	}
}
