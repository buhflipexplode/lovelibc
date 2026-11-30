#include <mcheck.h>

int mcheck(void (*abortfunc)(enum mcheck_status))
{
	(void)abortfunc;
	return -1;
}

int mcheck_pedantic(void (*abortfunc)(enum mcheck_status))
{
	(void)abortfunc;
	return -1;
}

void mcheck_check_all(void)
{
}

enum mcheck_status mprobe(void *ptr)
{
	(void)ptr;
	return MCHECK_DISABLED;
}

void mtrace(void)
{
}

void muntrace(void)
{
}
