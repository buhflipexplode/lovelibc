#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include "libc.h"

static int jb_saved_sp(jmp_buf env, uintptr_t *sp_out)
{
#if defined(__x86_64__)
	*sp_out = (uintptr_t)env[0].__jb[6];
	return 1;
#elif defined(__i386__)
	*sp_out = (uintptr_t)env[0].__jb[4];
	return 1;
#elif defined(__aarch64__)
	*sp_out = (uintptr_t)env[0].__jb[13];
	return 1;
#elif defined(__arm__)
	*sp_out = (uintptr_t)env[0].__jb[8];
	return 1;
#elif defined(__riscv)
	*sp_out = (uintptr_t)env[0].__jb[12];
	return 1;
#elif defined(__s390x__)
	*sp_out = (uintptr_t)env[0].__jb[9];
	return 1;
#else
	(void)env;
	(void)sp_out;
	return 0;
#endif
}

_Noreturn void __longjmp_chk(jmp_buf env, int val)
{
	uintptr_t saved_sp;
	uintptr_t cur_sp = (uintptr_t)__builtin_dwarf_cfa();

	if (jb_saved_sp(env, &saved_sp) && saved_sp < cur_sp) {
		stack_t ss;
		if (sigaltstack(0, &ss) == 0) {
			if (!(ss.ss_flags & SS_ONSTACK)
			    || (uintptr_t)(saved_sp - (uintptr_t)ss.ss_sp) < ss.ss_size)
				__chk_fail();
		}
	}
	longjmp(env, val);
}
