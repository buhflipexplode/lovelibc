#include <dlfcn.h>
#include "dynlink.h"

static int stub_dlclose(void *p)
{
	__dl_invalid_handle(p);
	return -1;
}

weak_alias(stub_dlclose, dlclose);
