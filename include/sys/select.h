#ifndef _SYS_SELECT_H
#define _SYS_SELECT_H
#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_size_t
#define __NEED_time_t
#define __NEED_suseconds_t
#define __NEED_struct_timeval
#define __NEED_struct_timespec
#define __NEED_sigset_t

#include <bits/alltypes.h>

#define FD_SETSIZE 1024

typedef unsigned long fd_mask;

typedef struct {
	unsigned long fds_bits[FD_SETSIZE / 8 / sizeof(long)];
} fd_set;

#define FD_ZERO(s) do { int __i; unsigned long *__b=(s)->fds_bits; for(__i=sizeof (fd_set)/sizeof (long); __i; __i--) *__b++=0; } while(0)
#ifdef __FORTIFY_LEVEL
long __fdelt_chk(long);
#ifndef __clang__
__attribute__((__warning__("bit outside of fd_set selected")))
#endif
long __fdelt_warn(long);

static __inline__ __attribute__((__always_inline__, __unused__))
long __fortify_fd_elt(long __d)
{
	if (__builtin_constant_p(__d) && (__d < 0 || __d >= FD_SETSIZE))
		return __fdelt_warn(__d);
	return __fdelt_chk(__d);
}

static __inline__ __attribute__((__always_inline__, __unused__))
unsigned long __fortify_fd_set(int __d, fd_set *__s)
{
	long __idx = __fortify_fd_elt(__d);
	return __s->fds_bits[__idx] |= (1UL << ((unsigned long)__d % (8 * sizeof(long))));
}

static __inline__ __attribute__((__always_inline__, __unused__))
unsigned long __fortify_fd_clr(int __d, fd_set *__s)
{
	long __idx = __fortify_fd_elt(__d);
	return __s->fds_bits[__idx] &= ~(1UL << ((unsigned long)__d % (8 * sizeof(long))));
}

static __inline__ __attribute__((__always_inline__, __unused__))
int __fortify_fd_isset(int __d, const fd_set *__s)
{
	long __idx = __fortify_fd_elt(__d);
	return !!(__s->fds_bits[__idx] & (1UL << ((unsigned long)__d % (8 * sizeof(long)))));
}

#define FD_SET(d, s)   __fortify_fd_set((d), (s))
#define FD_CLR(d, s)   __fortify_fd_clr((d), (s))
#define FD_ISSET(d, s) __fortify_fd_isset((d), (s))
#else
#define FD_SET(d, s)   ((s)->fds_bits[(d)/(8*sizeof(long))] |= (1UL<<((d)%(8*sizeof(long)))))
#define FD_CLR(d, s)   ((s)->fds_bits[(d)/(8*sizeof(long))] &= ~(1UL<<((d)%(8*sizeof(long)))))
#define FD_ISSET(d, s) !!((s)->fds_bits[(d)/(8*sizeof(long))] & (1UL<<((d)%(8*sizeof(long)))))
#endif

int select (int, fd_set *__restrict, fd_set *__restrict, fd_set *__restrict, struct timeval *__restrict);
int pselect (int, fd_set *__restrict, fd_set *__restrict, fd_set *__restrict, const struct timespec *__restrict, const sigset_t *__restrict);

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define NFDBITS (8*(int)sizeof(long))
#endif

#if _REDIR_TIME64
__REDIR(select, __select_time64);
__REDIR(pselect, __pselect_time64);
#endif

#ifdef __cplusplus
}
#endif
#endif
