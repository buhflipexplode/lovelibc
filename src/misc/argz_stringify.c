#include <argz.h>

void argz_stringify(char *argz, size_t len, int sep)
{
	if (len == 0)
		return;
	for (size_t i = 0; i < len - 1; i++) {
		if (argz[i] == '\0')
			argz[i] = (char)sep;
	}
}

weak_alias(argz_stringify, __argz_stringify);
