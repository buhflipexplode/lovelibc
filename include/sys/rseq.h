#ifndef _SYS_RSEQ_H
#define _SYS_RSEQ_H

#include <stddef.h>
#include <stdint.h>
#include <bits/rseq.h>

#ifdef __has_include
#if __has_include(<linux/rseq.h>)
#include <linux/rseq.h>
#endif
#endif

#ifndef _LINUX_RSEQ_H

enum rseq_cpu_id_state {
	RSEQ_CPU_ID_UNINITIALIZED = -1,
	RSEQ_CPU_ID_REGISTRATION_FAILED = -2
};

enum rseq_flags {
	RSEQ_FLAG_UNREGISTER = (1 << 0)
};

enum rseq_cs_flags_bit {
	RSEQ_CS_FLAG_NO_RESTART_ON_PREEMPT_BIT = 0,
	RSEQ_CS_FLAG_NO_RESTART_ON_SIGNAL_BIT = 1,
	RSEQ_CS_FLAG_NO_RESTART_ON_MIGRATE_BIT = 2
};

enum rseq_cs_flags {
	RSEQ_CS_FLAG_NO_RESTART_ON_PREEMPT = (1U << 0),
	RSEQ_CS_FLAG_NO_RESTART_ON_SIGNAL = (1U << 1),
	RSEQ_CS_FLAG_NO_RESTART_ON_MIGRATE = (1U << 2)
};

struct rseq_cs {
	uint32_t version;
	uint32_t flags;
	uint64_t start_ip;
	uint64_t post_commit_offset;
	uint64_t abort_ip;
} __attribute__((__aligned__(32)));

struct rseq {
	uint32_t cpu_id_start;
	uint32_t cpu_id;
	uint64_t rseq_cs;
	uint32_t flags;
	uint32_t node_id;
	uint32_t mm_cid;
} __attribute__((__aligned__(32)));

#endif /* _LINUX_RSEQ_H */

#ifdef __cplusplus
extern "C" {
#endif

extern const ptrdiff_t __rseq_offset;
extern const unsigned int __rseq_size;
extern const unsigned int __rseq_flags;

#ifdef __cplusplus
}
#endif

#endif /* _SYS_RSEQ_H */
