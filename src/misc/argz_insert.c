#include <argz.h>
#include <stdlib.h>
#include <string.h>

error_t argz_insert(char **restrict argz, size_t *restrict argz_len, char *restrict before, const char *restrict entry)
{
	size_t off, elen;
	char *p;

	if (!before)
		return argz_add(argz, argz_len, entry);

	if (!*argz || before < *argz || before >= *argz + *argz_len)
		return EINVAL;

	while (before > *argz && before[-1] != '\0')
		before--;

	off = (size_t)(before - *argz);
	elen = strlen(entry) + 1;
	if (elen > (size_t)-1 - *argz_len)
		return ENOMEM;

	p = realloc(*argz, *argz_len + elen);
	if (!p)
		return ENOMEM;

	memmove(p + off + elen, p + off, *argz_len - off);
	memcpy(p + off, entry, elen);
	*argz = p;
	*argz_len += elen;
	return 0;
}

weak_alias(argz_insert, __argz_insert);
