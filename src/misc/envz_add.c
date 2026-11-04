#include <envz.h>
#include <stdlib.h>
#include <string.h>

error_t envz_add(char **restrict envz, size_t *restrict envz_len,
	const char *restrict name, const char *restrict value)
{
	size_t nlen, vlen, add_len;
	char *buf, *dst;

	envz_remove(envz, envz_len, name);

	if (!value)
		return argz_add(envz, envz_len, name);

	nlen = strlen(name);
	vlen = strlen(value);
	if (nlen > (size_t)-1 - 2 || vlen > (size_t)-1 - nlen - 2)
		return ENOMEM;
	add_len = nlen + 1 + vlen + 1;
	if (add_len > (size_t)-1 - *envz_len)
		return ENOMEM;

	buf = realloc(*envz, *envz_len + add_len);
	if (!buf)
		return ENOMEM;

	dst = buf + *envz_len;
	memcpy(dst, name, nlen);
	dst[nlen] = '=';
	memcpy(dst + nlen + 1, value, vlen + 1);

	*envz = buf;
	*envz_len += add_len;
	return 0;
}
