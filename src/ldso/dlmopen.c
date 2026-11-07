#define _GNU_SOURCE
#include <dlfcn.h>
#include "dynlink.h"

static void *stub_dlmopen(Lmid_t nsid, const char *file, int mode)
{
	if (nsid == LM_ID_BASE)
		return dlopen(file, mode);
	__dl_seterr("Dynamic loading not supported");
	return 0;
}

weak_alias(stub_dlmopen, dlmopen);
