#include <stdlib.h>
#include <regex.h>
#include <langinfo.h>

int rpmatch(const char *response)
{
	regex_t re;
	int ret;

	if (!response)
		return -1;

	if (regcomp(&re, nl_langinfo(YESEXPR), REG_EXTENDED | REG_NOSUB) != 0)
		return -1;
	ret = regexec(&re, response, 0, 0, 0);
	regfree(&re);
	if (ret == 0)
		return 1;

	if (regcomp(&re, nl_langinfo(NOEXPR), REG_EXTENDED | REG_NOSUB) != 0)
		return -1;
	ret = regexec(&re, response, 0, 0, 0);
	regfree(&re);
	if (ret == 0)
		return 0;

	return -1;
}
