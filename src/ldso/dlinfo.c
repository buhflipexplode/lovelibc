#define _GNU_SOURCE
#include <dlfcn.h>
#include "dynlink.h"

int dlinfo(void *dso, int req, void *res)
{
	return __dlinfo(dso, req, res);
}
