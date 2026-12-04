#include <string.h>
#include <libgen.h>
#undef basename

char *basename(char *s)
{
	size_t i;
	if (!s || !*s) return ".";
	i = strlen(s)-1;
	for (; i&&s[i]=='/'; i--) s[i] = 0;
	for (; i&&s[i-1]!='/'; i--);
	return s+i;
}

weak_alias(basename, __xpg_basename);

char *__gnu_basename(const char *s)
{
	const char *p = strrchr(s, '/');
	return (char *)(p ? p + 1 : s);
}
