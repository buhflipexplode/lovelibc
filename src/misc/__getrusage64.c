#if defined(__i386__)

#include <sys/resource.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct __abi_rusage64 {
	struct {
		int64_t tv_sec;
		int64_t tv_usec;
	} ru_utime, ru_stime;
	long ru_fields[14];
};

typedef char __abi_ru64_chk_size[sizeof(struct __abi_rusage64) == 88 ? 1 : -1];
typedef char __abi_ru64_chk_utime[offsetof(struct __abi_rusage64, ru_utime) == 0 ? 1 : -1];
typedef char __abi_ru64_chk_stime[offsetof(struct __abi_rusage64, ru_stime) == 16 ? 1 : -1];
typedef char __abi_ru64_chk_fields[offsetof(struct __abi_rusage64, ru_fields) == 32 ? 1 : -1];
typedef char __abi_ru64_chk_last[offsetof(struct __abi_rusage64, ru_fields[13]) == 84 ? 1 : -1];

int __getrusage64(int who, struct __abi_rusage64 *ru)
{
	struct rusage tmp;
	if (!ru) {
		errno = EFAULT;
		return -1;
	}
	if (getrusage(who, &tmp) < 0)
		return -1;
	ru->ru_utime.tv_sec = (int64_t)tmp.ru_utime.tv_sec;
	ru->ru_utime.tv_usec = (int64_t)tmp.ru_utime.tv_usec;
	ru->ru_stime.tv_sec = (int64_t)tmp.ru_stime.tv_sec;
	ru->ru_stime.tv_usec = (int64_t)tmp.ru_stime.tv_usec;
	memcpy(ru->ru_fields, &tmp.ru_maxrss, 14 * sizeof(long));
	return 0;
}

#endif
