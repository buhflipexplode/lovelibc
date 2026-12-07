#include "pthread_impl.h"
#include "syscall.h"
#include <signal.h>

/* Keep SIGSYS unblocked in internal signal masks so SECCOMP_RET_TRAP
 * sandboxes can deliver synchronous SIGSYS traps for syscalls issued inside
 * libc critical sections instead of force-killing the thread. */
#define SIGSYS_BIT (1UL << (SIGSYS - 1))

static const unsigned long all_mask[] = {
#if ULONG_MAX == 0xffffffff && _NSIG > 65
	~SIGSYS_BIT, -1UL, -1UL, -1UL
#elif ULONG_MAX == 0xffffffff || _NSIG > 65
	~SIGSYS_BIT, -1UL
#else
	~SIGSYS_BIT
#endif
};

static const unsigned long app_mask[] = {
#if ULONG_MAX == 0xffffffff
#if _NSIG == 65
	0x7fffffffUL & ~SIGSYS_BIT, 0xfffffffcUL
#else
	0x7fffffffUL & ~SIGSYS_BIT, 0xfffffffcUL, -1UL, -1UL
#endif
#else
#if _NSIG == 65
	0xfffffffc7fffffffUL & ~SIGSYS_BIT
#else
	0xfffffffc7fffffffUL & ~SIGSYS_BIT, -1UL
#endif
#endif
};

void __block_all_sigs(void *set)
{
	__syscall(SYS_rt_sigprocmask, SIG_BLOCK, &all_mask, set, _NSIG/8);
}

void __block_app_sigs(void *set)
{
	__syscall(SYS_rt_sigprocmask, SIG_BLOCK, &app_mask, set, _NSIG/8);
}

void __restore_sigs(void *set)
{
	__syscall(SYS_rt_sigprocmask, SIG_SETMASK, set, 0, _NSIG/8);
}
