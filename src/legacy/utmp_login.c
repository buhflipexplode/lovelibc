#include <utmp.h>

void login(const struct utmp *ut)
{
	(void)ut;
}

int logout(const char *ut_line)
{
	(void)ut_line;
	return 0;
}

void logwtmp(const char *ut_line, const char *ut_name, const char *ut_host)
{
	(void)ut_line;
	(void)ut_name;
	(void)ut_host;
}
