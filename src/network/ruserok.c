#define _GNU_SOURCE
#include <errno.h>
#include <netdb.h>

int ruserok_af(const char *rhost, int superuser, const char *ruser,
	const char *luser, sa_family_t af)
{
	(void)rhost;
	(void)superuser;
	(void)ruser;
	(void)luser;
	(void)af;
	errno = EACCES;
	return -1;
}

int ruserok(const char *rhost, int superuser, const char *ruser, const char *luser)
{
	return ruserok_af(rhost, superuser, ruser, luser, AF_UNSPEC);
}

int iruserok_af(const void *raddr, int superuser, const char *ruser,
	const char *luser, sa_family_t af)
{
	(void)raddr;
	(void)superuser;
	(void)ruser;
	(void)luser;
	(void)af;
	errno = EACCES;
	return -1;
}

int iruserok(uint32_t raddr, int superuser, const char *ruser, const char *luser)
{
	return iruserok_af(&raddr, superuser, ruser, luser, AF_INET);
}
