#define _GNU_SOURCE
#include <fcntl.h>
#include "syscall.h"

int openat2(int dfd, const char *filename, const struct open_how *how, size_t usize)
{
	return syscall_cp(SYS_openat2, dfd, filename, how, usize);
}
