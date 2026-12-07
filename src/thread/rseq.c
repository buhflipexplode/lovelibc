#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <bits/rseq.h>
#include "pthread_impl.h"
#include "syscall.h"

#ifndef AT_RSEQ_FEATURE_SIZE
#define AT_RSEQ_FEATURE_SIZE 27
#endif
#ifndef AT_RSEQ_ALIGN
#define AT_RSEQ_ALIGN 28
#endif

#define RSEQ_CPU_ID_UNINITIALIZED       ((uint32_t)-1)
#define RSEQ_CPU_ID_REGISTRATION_FAILED ((uint32_t)-2)
#define RSEQ_FLAG_UNREGISTER            1U

/* Kernel rseq per-thread ABI area placed at a constant offset (__rseq_offset)
 * from the thread pointer so user-space critical sections and per-CPU caches
 * can read cpu_id / mm_cid in a single TP-relative load. */
struct rseq_abi {
	uint32_t cpu_id_start;
	uint32_t cpu_id;
	uint64_t rseq_cs;
	uint32_t flags;
	uint32_t node_id;
	uint32_t mm_cid;
};

ptrdiff_t __rseq_offset = 0;
unsigned int __rseq_size = 0;
unsigned int __rseq_flags = 0;

size_t __rseq_align = 32;
size_t __rseq_tail = 0;
size_t __rseq_tls_reserve = 0;

static unsigned int rseq_reg_len = 0;
static unsigned int rseq_feat_size = 0;

void __rseq_init_layout(size_t *aux)
{
	size_t aux_feat = aux ? aux[AT_RSEQ_FEATURE_SIZE] : 0;
	size_t aux_align = aux ? aux[AT_RSEQ_ALIGN] : 0;
	size_t al = aux_align > 32 ? aux_align : 32;
	size_t sz, feat, resv;

	if (al > 4096) al = 4096;
	if (al & (al - 1)) {
		size_t p = 32;
		while (p < al) p <<= 1;
		al = p;
	}

	sz = aux_feat > 32 ? aux_feat : 32;
	if (sz > 4096) sz = 4096;
	feat = (aux_feat >= 20 && aux_feat <= sz) ? aux_feat : 20;
	resv = (sz + al - 1) & ~(al - 1);

	__rseq_align = al;
	__rseq_tls_reserve = resv;
	rseq_reg_len = (unsigned int)sz;
	rseq_feat_size = (unsigned int)feat;

#ifdef TLS_ABOVE_TP
	/* TP sits above struct pthread (+ TP_OFFSET); place rseq below struct pthread. */
	size_t tot = (sizeof(struct pthread) + TP_OFFSET + resv + al - 1) & ~(al - 1);
	__rseq_tail = tot - sizeof(struct pthread) - TP_OFFSET;
	__rseq_offset = -(ptrdiff_t)tot;
#else
	/* TP points to struct pthread; place rseq immediately above struct pthread. */
	size_t off = (sizeof(struct pthread) + al - 1) & ~(al - 1);
	__rseq_tail = off - sizeof(struct pthread) + resv;
	__rseq_offset = (ptrdiff_t)off;
#endif
}

void __rseq_register_main(void)
{
	struct rseq_abi *r;
	if (!__rseq_tls_reserve || !rseq_reg_len) return;
	r = (struct rseq_abi *)(__get_tp() + __rseq_offset);
	memset(r, 0, __rseq_tls_reserve);
	r->cpu_id = RSEQ_CPU_ID_UNINITIALIZED;
#ifdef SYS_rseq
	if (__syscall(SYS_rseq, r, rseq_reg_len, 0, RSEQ_SIG) == 0) {
		__rseq_size = rseq_feat_size;
		__rseq_flags = 0;
		return;
	}
#endif
	__rseq_size = 0;
	__rseq_flags = 0;
	r->cpu_id = RSEQ_CPU_ID_REGISTRATION_FAILED;
}

void __rseq_register_thread(void)
{
	struct rseq_abi *r;
	if (!__rseq_tls_reserve) return;
	r = (struct rseq_abi *)(__get_tp() + __rseq_offset);
	if (!__rseq_size) {
		r->cpu_id = RSEQ_CPU_ID_REGISTRATION_FAILED;
		return;
	}
	r->rseq_cs = 0;
	r->flags = 0;
	r->cpu_id = RSEQ_CPU_ID_UNINITIALIZED;
#ifdef SYS_rseq
	if (__syscall(SYS_rseq, r, rseq_reg_len, 0, RSEQ_SIG) == 0)
		return;
#endif
	r->cpu_id = RSEQ_CPU_ID_REGISTRATION_FAILED;
}

void __rseq_unregister_thread(void)
{
	struct rseq_abi *r;
	if (!__rseq_size || !__rseq_tls_reserve) return;
	r = (struct rseq_abi *)(__get_tp() + __rseq_offset);
	if ((int32_t)r->cpu_id < 0) return;
#ifdef SYS_rseq
	__syscall(SYS_rseq, r, rseq_reg_len, RSEQ_FLAG_UNREGISTER, RSEQ_SIG);
#endif
	r->cpu_id = RSEQ_CPU_ID_UNINITIALIZED;
}

void __rseq_fork_child(void)
{
	struct rseq_abi *r;
	long ret;
	if (!__rseq_tls_reserve) return;
	r = (struct rseq_abi *)(__get_tp() + __rseq_offset);
	if (!__rseq_size) {
		r->cpu_id = RSEQ_CPU_ID_REGISTRATION_FAILED;
		return;
	}
#ifdef SYS_rseq
	/* Do not clobber r->cpu_id while rseq may already be registered
	 * (Linux >= 5.11 inherits rseq across fork and returns -EBUSY). */
	ret = __syscall(SYS_rseq, r, rseq_reg_len, 0, RSEQ_SIG);
	if (ret == 0 || ret == -EBUSY)
		return;
#endif
	r->cpu_id = RSEQ_CPU_ID_REGISTRATION_FAILED;
}
