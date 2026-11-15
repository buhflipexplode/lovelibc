#ifndef _SYS_FUTEX_H
#define _SYS_FUTEX_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_uint32_t
#define __NEED_uint64_t
#define __NEED_time_t
#define __NEED_clockid_t
#define __NEED_struct_timespec

#include <bits/alltypes.h>

#if defined(__has_include)
#if __has_include(<linux/futex.h>)
#include <linux/futex.h>
#endif
#endif

#ifndef _LINUX_FUTEX_H
#define _LINUX_FUTEX_H
#define FUTEX_WAITV_MAX 128
struct futex_waitv {
	uint64_t val;
	uint64_t uaddr;
	uint32_t flags;
	uint32_t __reserved;
};
#endif

#ifndef FUTEX_WAITV_MAX
#define FUTEX_WAITV_MAX 128
#endif
#ifndef FUTEX_32
#define FUTEX_32 2
#endif
#ifndef FUTEX_PRIVATE_FLAG
#define FUTEX_PRIVATE_FLAG 128
#endif
#ifndef FUTEX2_SIZE_U32
#define FUTEX2_SIZE_U32 0x02
#endif
#ifndef FUTEX2_PRIVATE
#define FUTEX2_PRIVATE FUTEX_PRIVATE_FLAG
#endif

int futex_waitv(struct futex_waitv *, unsigned int, unsigned int,
	struct timespec *, clockid_t);

#ifdef __cplusplus
}
#endif

#endif
