#include <stdlib.h>
#include "syscall.h"
#include "libc.h"

_Noreturn void __chk_fail(void)
{
	static const char msg[] = "*** buffer overflow detected ***: terminated\n";
	__syscall(SYS_write, 2, msg, sizeof msg - 1);
	abort();
}
