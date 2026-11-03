#include <argz.h>

size_t argz_count(const char *argz, size_t len)
{
	size_t count = 0;
	for (size_t i = 0; i < len; i++) {
		if (argz[i] == '\0')
			count++;
	}
	return count;
}

weak_alias(argz_count, __argz_count);
