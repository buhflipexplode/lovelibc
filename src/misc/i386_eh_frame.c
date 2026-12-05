#if defined(__i386__)

#define _GNU_SOURCE
#include <dlfcn.h>
#include "pthread_impl.h"

void __register_frame(const void *begin)
{
	union {
		void *p;
		void (*f)(const void *);
	} u;
	struct pthread *self = __pthread_self();

	if (self->eh_frame_depth)
		return;
	self->eh_frame_depth = 1;
	u.p = dlsym(RTLD_NEXT, "__register_frame");
	if (u.p && u.f != __register_frame)
		u.f(begin);
	self->eh_frame_depth = 0;
}

void __deregister_frame(const void *begin)
{
	union {
		void *p;
		void (*f)(const void *);
	} u;
	struct pthread *self = __pthread_self();

	if (self->eh_frame_depth)
		return;
	self->eh_frame_depth = 1;
	u.p = dlsym(RTLD_NEXT, "__deregister_frame");
	if (u.p && u.f != __deregister_frame)
		u.f(begin);
	self->eh_frame_depth = 0;
}

#endif
