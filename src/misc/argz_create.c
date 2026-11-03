#include <argz.h>
#include <stdlib.h>
#include <string.h>

error_t argz_create(char *const argv[], char **restrict argz, size_t *restrict len)
{
	size_t total = 0;
	char *buf, *dst;

	if (argv) {
		for (size_t i = 0; argv[i]; i++) {
			size_t slen = strlen(argv[i]) + 1;
			if (slen > (size_t)-1 - total)
				return ENOMEM;
			total += slen;
		}
	}

	if (total == 0) {
		*argz = 0;
		*len = 0;
		return 0;
	}

	buf = malloc(total);
	if (!buf)
		return ENOMEM;

	dst = buf;
	for (size_t i = 0; argv[i]; i++) {
		size_t slen = strlen(argv[i]) + 1;
		memcpy(dst, argv[i], slen);
		dst += slen;
	}

	*argz = buf;
	*len = total;
	return 0;
}

weak_alias(argz_create, __argz_create);
