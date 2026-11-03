#include <argz.h>
#include <stdlib.h>
#include <string.h>

error_t argz_replace(char **restrict argz, size_t *restrict argz_len,
	const char *restrict str, const char *restrict with,
	unsigned int *restrict replace_count)
{
	size_t str_len, with_len;
	size_t new_len = 0;
	unsigned int modified = 0;
	char *entry, *nbuf, *dst;

	if (!str || *str == '\0' || !*argz_len)
		return 0;

	if (!with)
		with = "";

	str_len = strlen(str);
	with_len = strlen(with);

	for (entry = 0; (entry = argz_next(*argz, *argz_len, entry)); ) {
		size_t elen = strlen(entry) + 1;
		size_t hits = 0;
		const char *cur = entry;
		const char *match;

		while ((match = strstr(cur, str))) {
			hits++;
			cur = match + str_len;
		}
		if (hits > 0) {
			modified++;
			if (with_len >= str_len) {
				size_t grow = with_len - str_len;
				if (grow && hits > ((size_t)-1 - elen) / grow)
					return ENOMEM;
				elen += hits * grow;
			} else {
				elen -= hits * (str_len - with_len);
			}
		}
		if (elen > (size_t)-1 - new_len)
			return ENOMEM;
		new_len += elen;
	}

	if (modified == 0)
		return 0;

	nbuf = malloc(new_len);
	if (!nbuf)
		return ENOMEM;

	dst = nbuf;
	for (entry = 0; (entry = argz_next(*argz, *argz_len, entry)); ) {
		const char *cur = entry;
		const char *match;

		while ((match = strstr(cur, str))) {
			size_t prefix = (size_t)(match - cur);
			memcpy(dst, cur, prefix);
			dst += prefix;
			memcpy(dst, with, with_len);
			dst += with_len;
			cur = match + str_len;
		}
		size_t tail = strlen(cur) + 1;
		memcpy(dst, cur, tail);
		dst += tail;
	}

	free(*argz);
	*argz = nbuf;
	*argz_len = new_len;
	if (replace_count)
		*replace_count += modified;
	return 0;
}

weak_alias(argz_replace, __argz_replace);
