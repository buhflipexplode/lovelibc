#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <syscall.h>
#include <ucontext.h>

/* Static layout assertions keep the C setup in sync with hardcoded struct
 * offsets and syscall constants in src/ucontext/x86_64/*.s. */
#define ASSERT_OFF(cond, tag) typedef char assert_##tag[(cond) ? 1 : -1]

ASSERT_OFF(offsetof(ucontext_t, uc_link) == 8, uc_link);
ASSERT_OFF(offsetof(ucontext_t, uc_mcontext.gregs) == 40, gregs);
ASSERT_OFF(offsetof(ucontext_t, uc_mcontext.fpregs) == 224, fpregs);
ASSERT_OFF(offsetof(ucontext_t, uc_sigmask) == 296, uc_sigmask);
ASSERT_OFF(offsetof(ucontext_t, __fpregs_mem) == 424, fpregs_mem);
ASSERT_OFF(offsetof(struct _fpstate, cwd) == 0, fp_cwd);
ASSERT_OFF(offsetof(struct _fpstate, mxcsr) == 24, fp_mxcsr);
ASSERT_OFF(SYS_rt_sigprocmask == 14, nr_rt_sigprocmask);
ASSERT_OFF(SIG_BLOCK == 0 && SIG_SETMASK == 2, sig_how);
ASSERT_OFF(_NSIG / 8 == 8, nsig_bytes);
ASSERT_OFF(EINVAL == 22, einval_val);

extern hidden void __start_context(void);

void makecontext(ucontext_t *ucp, void (*func)(void), int argc, ...)
{
	static const int arg_reg[6] = {
		REG_RDI, REG_RSI, REG_RDX, REG_RCX, REG_R8, REG_R9
	};
	uintptr_t top;
	greg_t *sp;
	int n_stack, i;
	va_list ap;

	if (!ucp)
		return;

	/* SysV AMD64 requires (RSP + 8) % 16 == 0 on function entry; sp[0] holds
	 * the return address (__start_context) followed by stack arguments 7..argc,
	 * and RBX (callee-saved) carries ucp into __start_context on return. */
	n_stack = argc > 6 ? argc - 6 : 0;
	top = ((uintptr_t)ucp->uc_stack.ss_sp + ucp->uc_stack.ss_size) & ~(uintptr_t)15;
	if (n_stack & 1)
		top -= sizeof(greg_t);
	sp = (greg_t *)top - (1 + n_stack);

	sp[0] = (greg_t)(uintptr_t)__start_context;
	ucp->uc_mcontext.gregs[REG_RIP] = (greg_t)(uintptr_t)func;
	ucp->uc_mcontext.gregs[REG_RSP] = (greg_t)(uintptr_t)sp;
	ucp->uc_mcontext.gregs[REG_RBX] = (greg_t)(uintptr_t)ucp;
	ucp->uc_mcontext.gregs[REG_RBP] = 0;

	va_start(ap, argc);
	for (i = 0; i < argc; i++) {
		greg_t val = va_arg(ap, greg_t);
		if (i < 6)
			ucp->uc_mcontext.gregs[arg_reg[i]] = val;
		else
			sp[1 + (i - 6)] = val;
	}
	va_end(ap);
}
