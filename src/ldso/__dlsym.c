#include <dlfcn.h>
#include "dynlink.h"

static void *stub_dlsym(void *restrict p, const char *restrict s, void *restrict ra)
{
	__dl_seterr("Symbol not found: %s", s);
	return 0;
}

static void *stub_dlvsym(void *restrict p, const char *restrict s, const char *restrict v, void *restrict ra)
{
	__dl_seterr("undefined symbol: %s, version %s", s ? s : "(null)", v ? v : "(null)");
	return 0;
}

weak_alias(stub_dlsym, __dlsym);
weak_alias(stub_dlvsym, __dlvsym);

#if _REDIR_TIME64
weak_alias(stub_dlsym, __dlsym_redir_time64);
weak_alias(stub_dlvsym, __dlvsym_redir_time64);
#endif
