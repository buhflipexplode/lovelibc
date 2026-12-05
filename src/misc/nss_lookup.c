#include <errno.h>
#include <nss.h>

int __nss_configure_lookup(const char *dbname, const char *service_line)
{
	if (!dbname || !service_line) {
		errno = EINVAL;
		return -1;
	}
	return 0;
}
