#if defined(__i386__)

#define _GNU_SOURCE
#include <dlfcn.h>
#include "pthread_impl.h"

/*
 * Legacy 32-bit binaries and crtbegin stubs call __register_frame /
 * __deregister_frame directly against libc. Forward to libgcc_s if loaded
 * after libc in symbol search order, using per-thread eh_frame_depth to guard
 * against recursive self-resolution.
 */
static void forward_eh_frame_op(const char *sym, void (*self_fn)(const void *),
                                const void *begin)
{
	union {
		void *p;
		void (*f)(const void *);
	} u;
	struct pthread *self = __pthread_self();

	if (self->eh_frame_depth)
		return;
	self->eh_frame_depth = 1;
	u.p = dlsym(RTLD_NEXT, sym);
	if (u.p && u.f != self_fn)
		u.f(begin);
	self->eh_frame_depth = 0;
}

void __register_frame(const void *begin)
{
	forward_eh_frame_op("__register_frame", __register_frame, begin);
}

void __deregister_frame(const void *begin)
{
	forward_eh_frame_op("__deregister_frame", __deregister_frame, begin);
}

#endif
