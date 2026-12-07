#if defined(__i386__)

#include <sys/shm.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../ipc/ipc.h"

/*
 * 32-bit x86 64-bit-time_t System V shared-memory control ABI bridge
 * (__shmctl64): translates between our native shmid_ds and the 84-byte
 * packed-alignment i386 time64 ABI struct (where int64_t timestamps align to
 * 4 bytes rather than 8).
 */
struct __abi_shmid_ds64 {
	struct ipc_perm shm_perm;
	uint32_t shm_segsz;
	int64_t shm_atime;
	int64_t shm_dtime;
	int64_t shm_ctime;
	int32_t shm_cpid;
	int32_t shm_lpid;
	uint32_t shm_nattch;
	uint32_t __unused[2];
};

typedef char __abi_shm64_chk_size[sizeof(struct __abi_shmid_ds64) == 84 ? 1 : -1];
typedef char __abi_shm64_chk_perm[sizeof(struct ipc_perm) == 36 ? 1 : -1];
typedef char __abi_shm64_chk_segsz[offsetof(struct __abi_shmid_ds64, shm_segsz) == 36 ? 1 : -1];
typedef char __abi_shm64_chk_atime[offsetof(struct __abi_shmid_ds64, shm_atime) == 40 ? 1 : -1];
typedef char __abi_shm64_chk_dtime[offsetof(struct __abi_shmid_ds64, shm_dtime) == 48 ? 1 : -1];
typedef char __abi_shm64_chk_ctime[offsetof(struct __abi_shmid_ds64, shm_ctime) == 56 ? 1 : -1];
typedef char __abi_shm64_chk_cpid[offsetof(struct __abi_shmid_ds64, shm_cpid) == 64 ? 1 : -1];
typedef char __abi_shm64_chk_lpid[offsetof(struct __abi_shmid_ds64, shm_lpid) == 68 ? 1 : -1];
typedef char __abi_shm64_chk_nattch[offsetof(struct __abi_shmid_ds64, shm_nattch) == 72 ? 1 : -1];
typedef char __abi_shm64_chk_unused[offsetof(struct __abi_shmid_ds64, __unused) == 76 ? 1 : -1];

int __shmctl64(int id, int cmd, void *buf)
{
	struct shmid_ds tmp;
	int raw = cmd & ~IPC_64;

	switch (raw) {
	case IPC_STAT & ~IPC_64:
	case SHM_STAT & ~IPC_64:
	case SHM_STAT_ANY & ~IPC_64: {
		struct __abi_shmid_ds64 *abi = buf;
		if (!abi) {
			errno = EFAULT;
			return -1;
		}
		int r = shmctl(id, raw | IPC_TIME64, &tmp);
		if (r < 0)
			return r;
		memset(abi, 0, sizeof *abi);
		abi->shm_perm = tmp.shm_perm;
		abi->shm_segsz = (uint32_t)tmp.shm_segsz;
		abi->shm_atime = (int64_t)tmp.shm_atime;
		abi->shm_dtime = (int64_t)tmp.shm_dtime;
		abi->shm_ctime = (int64_t)tmp.shm_ctime;
		abi->shm_cpid = (int32_t)tmp.shm_cpid;
		abi->shm_lpid = (int32_t)tmp.shm_lpid;
		abi->shm_nattch = (uint32_t)tmp.shm_nattch;
		return r;
	}
	case IPC_SET:
		if (!buf) {
			errno = EFAULT;
			return -1;
		}
		memset(&tmp, 0, sizeof tmp);
		tmp.shm_perm = ((const struct __abi_shmid_ds64 *)buf)->shm_perm;
		return shmctl(id, IPC_SET, &tmp);
	default:
		return shmctl(id, raw, buf);
	}
}

#endif
