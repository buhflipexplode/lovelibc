#include <argz.h>
#include <stdlib.h>
#include <string.h>

error_t argz_append(char **restrict argz, size_t *restrict argz_len, const char *restrict buf, size_t buf_len)
{
	char *p;

	if (buf_len == 0)
		return 0;
	if (buf_len > (size_t)-1 - *argz_len)
		return ENOMEM;

	p = realloc(*argz, *argz_len + buf_len);
	if (!p)
		return ENOMEM;

	memcpy(p + *argz_len, buf, buf_len);
	*argz = p;
	*argz_len += buf_len;
	return 0;
}

weak_alias(argz_append, __argz_append);
