#include <argz.h>

error_t argz_create_sep(const char *restrict string, int sep, char **restrict argz, size_t *restrict len)
{
	*argz = 0;
	*len = 0;
	return argz_add_sep(argz, len, string, sep);
}

weak_alias(argz_create_sep, __argz_create_sep);
