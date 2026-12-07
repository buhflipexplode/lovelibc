#ifndef _UCONTEXT_H
#define _UCONTEXT_H
#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#ifdef _GNU_SOURCE
#ifndef __ucontext
#define __ucontext ucontext
#endif
#endif

#define __NEED_size_t
#define __NEED_sigset_t
#include <bits/alltypes.h>

#ifndef __DEFINED_stack_t
#define __DEFINED_stack_t
struct sigaltstack;
typedef struct sigaltstack stack_t;
#endif

/* Pull only mcontext_t/ucontext_t from <bits/signal.h> without polluting the
 * caller's namespace with signal numbers or struct sigaction. */
#define __NEED_ucontext_t
#define __ONLY_NEED_UCONTEXT_T
#include <bits/signal.h>
#undef __ONLY_NEED_UCONTEXT_T
#undef __NEED_ucontext_t

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define NGREG (sizeof(gregset_t)/sizeof(greg_t))
#endif

int  getcontext(ucontext_t *);
void makecontext(ucontext_t *, void (*)(void), int, ...);
int  setcontext(const ucontext_t *);
int  swapcontext(ucontext_t *__restrict, const ucontext_t *__restrict);

#ifdef __cplusplus
}
#endif
#endif
