#define _GNU_SOURCE
#include <errno.h>
#include <ucontext.h>

int setcontext(const ucontext_t *ucp)
{
	(void)ucp;
	errno = ENOSYS;
	return -1;
}
