#include <argz.h>
#include <string.h>

error_t argz_add(char **restrict argz, size_t *restrict argz_len, const char *restrict str)
{
	if (!str)
		return 0;
	return argz_append(argz, argz_len, str, strlen(str) + 1);
}

weak_alias(argz_add, __argz_add);
