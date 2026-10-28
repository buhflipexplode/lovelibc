#define _GNU_SOURCE
#include <dlfcn.h>

static int stub_dladdr1(const void *addr, Dl_info *info, void **extra_info, int flags)
{
	return 0;
}

weak_alias(stub_dladdr1, dladdr1);
