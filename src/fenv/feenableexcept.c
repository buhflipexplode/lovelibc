#define _GNU_SOURCE
#include <fenv.h>

int feenableexcept(int excepts)
{
	return (excepts & FE_ALL_EXCEPT) == 0 ? 0 : -1;
}

int fedisableexcept(int excepts)
{
	(void)excepts;
	return 0;
}

int fegetexcept(void)
{
	return 0;
}
