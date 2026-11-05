#define _GNU_SOURCE
#include <errno.h>
#include <ucontext.h>

int swapcontext(ucontext_t *restrict oucp, const ucontext_t *restrict ucp)
{
	(void)oucp;
	(void)ucp;
	errno = ENOSYS;
	return -1;
}
