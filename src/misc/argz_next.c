#include <argz.h>
#include <string.h>

char *argz_next(const char *restrict argz, size_t argz_len, const char *restrict entry)
{
	const char *end = argz + argz_len;
	const char *nul;

	if (!entry)
		return argz_len > 0 ? (char *)argz : 0;

	if (entry < argz || entry >= end)
		return 0;

	nul = memchr(entry, '\0', (size_t)(end - entry));
	if (!nul || nul + 1 >= end)
		return 0;

	return (char *)(nul + 1);
}

weak_alias(argz_next, __argz_next);
