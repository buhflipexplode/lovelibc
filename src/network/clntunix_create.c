#include <errno.h>

void *clntunix_create(void *raddr, unsigned long prog, unsigned long vers,
	int *sockp, unsigned sendsz, unsigned recvsz)
{
	(void)raddr;
	(void)prog;
	(void)vers;
	(void)sockp;
	(void)sendsz;
	(void)recvsz;
	errno = ENOTSUP;
	return 0;
}
