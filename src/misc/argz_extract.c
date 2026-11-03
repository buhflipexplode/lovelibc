#include <argz.h>
#include <string.h>

void argz_extract(const char *restrict argz, size_t len, char **restrict argv)
{
	while (len > 0) {
		size_t step = strnlen(argz, len);
		if (step < len)
			step++;
		*argv++ = (char *)argz;
		argz += step;
		len -= step;
	}
	*argv = 0;
}

weak_alias(argz_extract, __argz_extract);
