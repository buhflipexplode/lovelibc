#include <libintl.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include "atomic.h"

extern int _nl_msg_cat_cntr;

char *bind_textdomain_codeset(const char *domainname, const char *codeset)
{
	if (codeset && strcasecmp(codeset, "UTF-8")) {
		errno = EINVAL;
		return 0;
	}
	if (codeset) a_inc(&_nl_msg_cat_cntr);
	return "UTF-8";
}
