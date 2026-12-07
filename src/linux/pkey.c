#define _GNU_SOURCE
#include <errno.h>
#include <sys/mman.h>
#include "syscall.h"

int pkey_alloc(unsigned int flags, unsigned int access_rights)
{
#ifdef SYS_pkey_alloc
	return syscall(SYS_pkey_alloc, flags, access_rights);
#else
	return __syscall_ret(-ENOSYS);
#endif
}

int pkey_free(int pkey)
{
#ifdef SYS_pkey_free
	return syscall(SYS_pkey_free, pkey);
#else
	return __syscall_ret(-ENOSYS);
#endif
}

int pkey_mprotect(void *addr, size_t len, int prot, int pkey)
{
#ifdef SYS_pkey_mprotect
	return syscall(SYS_pkey_mprotect, addr, len, prot, pkey);
#else
	return __syscall_ret(-ENOSYS);
#endif
}

#ifdef __x86_64__
/* Check CPUID.07H:ECX.OSPKE [bit 4] to confirm the OS enabled CR4.PKE before
 * executing unprivileged RDPKRU (0f 01 ee) / WRPKRU (0f 01 ef) instructions,
 * which otherwise raise #UD. Each protection key 0..15 occupies 2 bits in PKRU. */
static int has_ospke(void)
{
	unsigned int eax, ebx, ecx, edx;
	__asm__ __volatile__("cpuid"
		: "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
		: "a"(0));
	if (eax < 7)
		return 0;
	__asm__ __volatile__("cpuid"
		: "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
		: "a"(7), "c"(0));
	return (ecx >> 4) & 1;
}

static unsigned int read_pkru(void)
{
	unsigned int pkru;
	__asm__ __volatile__(".byte 0x0f, 0x01, 0xee"
		: "=a"(pkru)
		: "c"(0)
		: "edx");
	return pkru;
}

static void write_pkru(unsigned int pkru)
{
	__asm__ __volatile__(".byte 0x0f, 0x01, 0xef"
		:
		: "a"(pkru), "c"(0), "d"(0));
}
#endif

int pkey_get(int pkey)
{
	if ((unsigned int)pkey > 15) {
		errno = EINVAL;
		return -1;
	}
#ifdef __x86_64__
	if (!has_ospke()) {
		errno = ENOSYS;
		return -1;
	}
	return (int)((read_pkru() >> (2 * pkey)) & 3U);
#else
	errno = ENOSYS;
	return -1;
#endif
}

int pkey_set(int pkey, unsigned int access_rights)
{
	if ((unsigned int)pkey > 15 || access_rights > 3U) {
		errno = EINVAL;
		return -1;
	}
#ifdef __x86_64__
	if (!has_ospke()) {
		errno = ENOSYS;
		return -1;
	}
	unsigned int pkru = read_pkru();
	pkru = (pkru & ~(3U << (2 * pkey))) | (access_rights << (2 * pkey));
	write_pkru(pkru);
	return 0;
#else
	errno = ENOSYS;
	return -1;
#endif
}
