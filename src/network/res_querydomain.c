#define _BSD_SOURCE
#include <errno.h>
#include <netdb.h>
#include <resolv.h>
#include <string.h>

static int build_qdomain(const char *name, const char *domain, char *tmp, size_t cap)
{
	size_t nl = strnlen(name, cap);
	size_t dl = strnlen(domain, cap);

	if (nl && name[nl - 1] == '.')
		nl--;
	if (nl + dl + 2 > cap)
		return -1;
	memcpy(tmp, name, nl);
	tmp[nl] = '.';
	memcpy(tmp + nl + 1, domain, dl + 1);
	return 0;
}

int res_querydomain(const char *name, const char *domain, int class, int type,
	unsigned char *dest, int len)
{
	char tmp[255];

	if (!domain || !*domain)
		return res_query(name, class, type, dest, len);
	if (build_qdomain(name, domain, tmp, sizeof tmp) < 0) {
		h_errno = NO_RECOVERY;
		return -1;
	}
	return res_query(tmp, class, type, dest, len);
}

int res_nquerydomain(res_state statp, const char *name, const char *domain,
	int class, int type, unsigned char *answer, int anslen)
{
	char tmp[255];

	if (!statp || !name) {
		if (statp) statp->res_h_errno = NO_RECOVERY;
		errno = EINVAL;
		return -1;
	}
	if (!domain || !*domain)
		return res_nquery(statp, name, class, type, answer, anslen);
	if (build_qdomain(name, domain, tmp, sizeof tmp) < 0) {
		statp->res_h_errno = NO_RECOVERY;
		h_errno = NO_RECOVERY;
		return -1;
	}
	return res_nquery(statp, tmp, class, type, answer, anslen);
}

weak_alias(res_nquerydomain, __res_nquerydomain);
