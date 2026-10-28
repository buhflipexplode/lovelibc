#include "pthread_impl.h"

unsigned __default_stacksize = DEFAULT_STACK_SIZE;
unsigned __default_guardsize = DEFAULT_GUARD_SIZE;
int __default_sigmask_set = 0;
sigset_t __default_sigmask = { 0 };
