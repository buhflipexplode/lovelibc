#ifndef	_POLL_H
#define	_POLL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#include <bits/poll.h>

#define POLLIN     0x001
#define POLLPRI    0x002
#define POLLOUT    0x004
#define POLLERR    0x008
#define POLLHUP    0x010
#define POLLNVAL   0x020
#define POLLRDNORM 0x040
#define POLLRDBAND 0x080
#ifndef POLLWRNORM
#define POLLWRNORM 0x100
#define POLLWRBAND 0x200
#endif
#ifndef POLLMSG
#define POLLMSG    0x400
#define POLLREMOVE 0x1000
#define POLLRDHUP  0x2000
#endif

typedef unsigned long nfds_t;

struct pollfd {
	int fd;
	short events;
	short revents;
};

int poll (struct pollfd *, nfds_t, int);

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define __NEED_time_t
#define __NEED_struct_timespec
#define __NEED_sigset_t
#include <bits/alltypes.h>
int ppoll(struct pollfd *, nfds_t, const struct timespec *, const sigset_t *);
#endif

#if _REDIR_TIME64
#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
__REDIR(ppoll, __ppoll_time64);
#endif
#endif

#ifdef __FORTIFY_LEVEL
int __poll_chk(struct pollfd *, nfds_t, int, __SIZE_TYPE__);
int __fortify_poll(struct pollfd *, nfds_t, int) __asm__("poll");

__fortify_inline int poll(struct pollfd *const __fds __fortify_pos1, nfds_t __nfds, int __to)
{
	__SIZE_TYPE__ __sz = __bos(__fds);
	if (__sz != (__SIZE_TYPE__)-1 && (!__builtin_constant_p(__nfds) || __nfds > __sz / sizeof(*__fds)))
		return __poll_chk(__fds, __nfds, __to, __sz);
	return __fortify_poll(__fds, __nfds, __to);
}

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#if _REDIR_TIME64
int __ppoll64_chk(struct pollfd *, nfds_t, const struct timespec *, const sigset_t *, __SIZE_TYPE__);
int __fortify_ppoll(struct pollfd *, nfds_t, const struct timespec *, const sigset_t *) __asm__("__ppoll_time64");
#else
int __ppoll_chk(struct pollfd *, nfds_t, const struct timespec *, const sigset_t *, __SIZE_TYPE__);
int __fortify_ppoll(struct pollfd *, nfds_t, const struct timespec *, const sigset_t *) __asm__("ppoll");
#endif

__fortify_inline int ppoll(struct pollfd *const __fds __fortify_pos1, nfds_t __nfds, const struct timespec *__to, const sigset_t *__ss)
{
	__SIZE_TYPE__ __sz = __bos(__fds);
	if (__sz != (__SIZE_TYPE__)-1 && (!__builtin_constant_p(__nfds) || __nfds > __sz / sizeof(*__fds)))
#if _REDIR_TIME64
		return __ppoll64_chk(__fds, __nfds, __to, __ss, __sz);
#else
		return __ppoll_chk(__fds, __nfds, __to, __ss, __sz);
#endif
	return __fortify_ppoll(__fds, __nfds, __to, __ss);
}
#endif
#endif

#ifdef __cplusplus
}
#endif

#endif
