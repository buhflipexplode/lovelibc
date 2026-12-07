#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <syscall.h>
#include <ucontext.h>

/* Static layout assertions keep the C setup in sync with hardcoded struct
 * offsets and syscall constants in src/ucontext/aarch64/*.s. */
#define ASSERT_OFF(cond, tag) typedef char assert_##tag[(cond) ? 1 : -1]

ASSERT_OFF(offsetof(ucontext_t, uc_link) == 8, uc_link);
ASSERT_OFF(offsetof(ucontext_t, uc_sigmask) == 40, uc_sigmask);
ASSERT_OFF(offsetof(ucontext_t, uc_mcontext.regs) == 184, regs);
ASSERT_OFF(offsetof(ucontext_t, uc_mcontext.sp) == 432, sp);
ASSERT_OFF(offsetof(ucontext_t, uc_mcontext.pc) == 440, pc);
ASSERT_OFF(offsetof(ucontext_t, uc_mcontext.__reserved) == 464, reserved);
ASSERT_OFF(offsetof(struct fpsimd_context, fpsr) == 8, fpsr);
ASSERT_OFF(offsetof(struct fpsimd_context, fpcr) == 12, fpcr);
ASSERT_OFF(offsetof(struct fpsimd_context, vregs) == 16, vregs);
ASSERT_OFF(sizeof(struct fpsimd_context) == 528, fpsimd_size);
ASSERT_OFF(FPSIMD_MAGIC == 0x46508001U, fpsimd_magic);
ASSERT_OFF(SYS_rt_sigprocmask == 135, nr_rt_sigprocmask);
ASSERT_OFF(SIG_BLOCK == 0 && SIG_SETMASK == 2, sig_how);
ASSERT_OFF(_NSIG / 8 == 8, nsig_bytes);
ASSERT_OFF(EINVAL == 22, einval_val);

extern hidden void __start_context(void);

void makecontext(ucontext_t *ucp, void (*func)(void), int argc, ...)
{
	uintptr_t top;
	unsigned long *sp;
	size_t stack_bytes;
	int n_stack, i;
	va_list ap;

	if (!ucp)
		return;

	/* AAPCS64 requires 16-byte SP alignment at entry; x30 (LR) returns directly
	 * to __start_context with ucp preserved in callee-saved x19. */
	n_stack = argc > 8 ? argc - 8 : 0;
	top = ((uintptr_t)ucp->uc_stack.ss_sp + ucp->uc_stack.ss_size) & ~(uintptr_t)15;
	stack_bytes = ((size_t)n_stack * sizeof(unsigned long) + 15) & ~(size_t)15;
	sp = (unsigned long *)(top - stack_bytes);

	ucp->uc_mcontext.pc = (unsigned long)(uintptr_t)func;
	ucp->uc_mcontext.sp = (unsigned long)(uintptr_t)sp;
	ucp->uc_mcontext.regs[30] = (unsigned long)(uintptr_t)__start_context;
	ucp->uc_mcontext.regs[19] = (unsigned long)(uintptr_t)ucp;
	ucp->uc_mcontext.regs[29] = 0;

	va_start(ap, argc);
	for (i = 0; i < argc; i++) {
		unsigned long val = va_arg(ap, unsigned long);
		if (i < 8)
			ucp->uc_mcontext.regs[i] = val;
		else
			sp[i - 8] = val;
	}
	va_end(ap);
}
