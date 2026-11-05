#define _GNU_SOURCE
#include <ucontext.h>

void makecontext(ucontext_t *ucp, void (*func)(void), int argc, ...)
{
	(void)ucp;
	(void)func;
	(void)argc;
}
