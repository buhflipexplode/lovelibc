#include <argz.h>
#include <stdlib.h>
#include <string.h>

error_t argz_add_sep(char **restrict argz, size_t *restrict argz_len, const char *restrict string, int delim)
{
	char d = (char)delim;
	size_t extra_nul, add_len = 0;
	const char *p;
	char *buf, *dst;

	if (!string || *string == '\0')
		return 0;

	extra_nul = (*argz_len > 0 && (*argz)[*argz_len - 1] != '\0') ? 1 : 0;

	if (d == '\0') {
		add_len = strlen(string) + 1;
	} else {
		p = string;
		while (*p == d)
			p++;
		while (*p) {
			add_len++;
			if (*p == d) {
				while (*p == d)
					p++;
			} else {
				p++;
			}
		}
		add_len++;
	}

	if (add_len > (size_t)-1 - *argz_len - extra_nul)
		return ENOMEM;

	buf = realloc(*argz, *argz_len + extra_nul + add_len);
	if (!buf)
		return ENOMEM;

	dst = buf + *argz_len;
	if (extra_nul)
		*dst++ = '\0';

	if (d == '\0') {
		memcpy(dst, string, add_len);
	} else {
		p = string;
		while (*p == d)
			p++;
		while (*p) {
			if (*p == d) {
				*dst++ = '\0';
				while (*p == d)
					p++;
			} else {
				*dst++ = *p++;
			}
		}
		*dst++ = '\0';
	}

	*argz = buf;
	*argz_len += extra_nul + add_len;
	return 0;
}

weak_alias(argz_add_sep, __argz_add_sep);
