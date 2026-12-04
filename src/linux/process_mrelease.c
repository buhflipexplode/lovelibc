#define _GNU_SOURCE
#include <sys/mman.h>
#include "syscall.h"

int process_mrelease(int pidfd, unsigned flags)
{
	return syscall(SYS_process_mrelease, pidfd, flags);
}
