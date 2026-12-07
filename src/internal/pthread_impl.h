#ifndef _PTHREAD_IMPL_H
#define _PTHREAD_IMPL_H

#include <pthread.h>
#include <stddef.h>
#include <signal.h>
#include <errno.h>
#include <limits.h>
#include <sys/mman.h>
#include "libc.h"
#include "syscall.h"
#include "atomic.h"
#include "futex.h"

#include "pthread_arch.h"

#define pthread __pthread

struct pthread {
	/* Part 1 -- ABI-fixed TCB header fields accessed directly off the
	 * thread pointer (e.g. %fs:0x00 self, %fs:0x10 self_alias for foreign
	 * tcbhead_t callers, %fs:0x28 stack protector canary on x86_64). */
	struct pthread *self;
#ifndef TLS_ABOVE_TP
	uintptr_t *dtv;
#endif
	struct pthread *self_alias;
	uintptr_t tcb_pad;
	uintptr_t sysinfo;
#ifndef TLS_ABOVE_TP
#ifdef CANARY_PAD
	uintptr_t canary_pad;
#endif
	uintptr_t canary;
#endif

	/* Part 2 -- internal runtime state, plus fixed-offset x86_64 ABI slots.
	 * Note: robust_list_prev must immediately precede robust_list.head so
	 * list unlink writes to ((char *)next - sizeof(void *)) remain valid
	 * when next == &robust_list.head. */
	struct pthread *prev, *next;
	int tid;
	int errno_val;
	volatile int detach_state;
	volatile int cancel;
	volatile unsigned char canceldisable, cancelasync;
	unsigned char tsd_used:1;
	unsigned char dlerror_flag:1;
	unsigned char *map_base;
	size_t map_size;
	void *stack;
	size_t stack_size;
	size_t guard_size;
	void *result;
	struct __ptcb *cancelbuf;
	void *cancel_unwind_buf;
	void **tsd;
	volatile void *volatile robust_list_prev;
	struct {
		volatile void *volatile head;
		long off;
		volatile void *volatile pending;
	} robust_list;
	int h_errno_val;
	volatile int timer_id;
	locale_t locale;
	volatile int killlock[1];
	char *dlerror_buf;
	void *stdio_locks;
	void *tls_dtors;
	int audit_depth;
	int nss_depth;
	int eh_frame_depth;
#if defined(__x86_64__)
	/* Fixed x86_64 TCB offsets:
	 *   0x100: malloc_tls fast-path allocator cache (%fs:0x100)
	 *   0x690..0x6a0: stackblock/size/guardsize probed directly off %fs
	 *                 by sanitizers, Wine, and runtime stack unwinders. */
	int __abi_stack_pad0;
	void *malloc_tls;
	unsigned char __abi_stack_pad[0x690 - 0x108];
	void *abi_stackblock;
	size_t abi_stackblock_size;
	size_t abi_guardsize;
#else
	void *malloc_tls;
#endif

	/* Part 3 -- the positions of these fields relative to
	 * the end of the structure is external and internal ABI. */
#ifdef TLS_ABOVE_TP
	uintptr_t canary;
	uintptr_t *dtv;
#endif
};

#if defined(__x86_64__) && !defined(__ILP32__)
typedef char __tcb_chk_self[offsetof(struct pthread, self) == 0x00 ? 1 : -1];
typedef char __tcb_chk_self_alias[offsetof(struct pthread, self_alias) == 0x10 ? 1 : -1];
typedef char __tcb_chk_canary[offsetof(struct pthread, canary) == 0x28 ? 1 : -1];
typedef char __tcb_chk_malloc_tls[offsetof(struct pthread, malloc_tls) == 0x100 ? 1 : -1];
typedef char __tcb_chk_stackblock[offsetof(struct pthread, abi_stackblock) == 0x690 ? 1 : -1];
typedef char __tcb_chk_stackblock_sz[offsetof(struct pthread, abi_stackblock_size) == 0x698 ? 1 : -1];
typedef char __tcb_chk_guardsize[offsetof(struct pthread, abi_guardsize) == 0x6a0 ? 1 : -1];
#endif

enum {
	DT_EXITED = 0,
	DT_EXITING,
	DT_JOINABLE,
	DT_DETACHED,
};

#define __SU (sizeof(size_t)/sizeof(int))

#define _a_stacksize __u.__s[0]
#define _a_guardsize __u.__s[1]
#define _a_stackaddr __u.__s[2]
#define _a_detach __u.__i[3*__SU+0]
#define _a_sched __u.__i[3*__SU+1]
#define _a_policy __u.__i[3*__SU+2]
#define _a_prio __u.__i[3*__SU+3]
#define _a_cpuset __u.__s[sizeof(long)==8 ? 5 : 7]
#define _a_sigmask __u.__s[sizeof(long)==8 ? 6 : 8]

struct __attr_cpuset {
	size_t size;
	unsigned char data[];
};
/* Mutex layout matches foreign static initializers (e.g. _m_type at byte 16
 * on LP64 / byte 12 on ILP32 for PTHREAD_*_MUTEX_INITIALIZER_NP, _m_owner at
 * byte 8 on LP64). __ROBUST_LIST_OFF is offsetof(_m_lock) - offsetof(_m_next). */
#define _m_lock __u.__vi[0]
#define _m_count __u.__i[1]
#ifdef __LP64__
#define _m_owner __u.__vi[2]
#define _m_waiters __u.__vi[3]
#define _m_type __u.__i[4]
#define _m_type_vi __u.__vi[4]
#define _m_prev __u.__p[3]
#define _m_next __u.__p[4]
#define _M_SET_OWNER(m, v) a_store(&(m)->_m_owner, (v))
#else
#define _m_waiters __u.__vi[2]
#define _m_type __u.__i[3]
#define _m_type_vi __u.__vi[3]
#define _m_prev __u.__p[4]
#define _m_next __u.__p[5]
#define _M_SET_OWNER(m, v) ((void)0)
#endif
#define MUTEX_ROBUST_OR_PI 12 /* bit 2 (robust = 4) | bit 3 (PI = 8) */
#define __ROBUST_LIST_OFF ((long)(-(ptrdiff_t)(sizeof(void *) == 8 ? 32 : 20)))

#define _c_shared __u.__p[0]
#define _c_seq __u.__vi[2]
#define _c_waiters __u.__vi[3]
#define _c_clock __u.__i[4]
#define _c_lock __u.__vi[8]
#define _c_head __u.__p[1]
#define _c_tail __u.__p[5]

/* _rw_kind sits at byte 48 on LP64 / byte 24 on ILP32 to match
 * PTHREAD_RWLOCK_WRITER_NONRECURSIVE_INITIALIZER_NP (kind == 2). */
#define _rw_lock __u.__vi[0]
#define _rw_waiters __u.__vi[1]
#define _rw_shared __u.__i[2]
#define _rw_owner __u.__vi[3]
#define _rw_kind __u.__i[sizeof(long)==8 ? 12 : 6]
#define _rw_wr_waiters __u.__vi[5]
#define RWLOCK_PREFER_WRITER_NONRECURSIVE 2

static inline int __rwlock_prefers_writer(const pthread_rwlock_t *rw)
{
	return (rw->_rw_kind & 0xff) == RWLOCK_PREFER_WRITER_NONRECURSIVE;
}
#define _b_lock __u.__vi[0]
#define _b_waiters __u.__vi[1]
#define _b_limit __u.__i[2]
#define _b_count __u.__vi[3]
#define _b_waiters2 __u.__vi[4]
#define _b_inst __u.__p[3]

#ifndef TP_OFFSET
#define TP_OFFSET 0
#endif

#ifndef DTP_OFFSET
#define DTP_OFFSET 0
#endif

#ifdef TLS_ABOVE_TP
#define TP_ADJ(p) ((char *)(p) + sizeof(struct pthread) + TP_OFFSET)
#define __pthread_self() ((pthread_t)(__get_tp() - sizeof(struct __pthread) - TP_OFFSET))
#else
#define TP_ADJ(p) (p)
#define __pthread_self() ((pthread_t)__get_tp())
#endif

#ifndef tls_mod_off_t
#define tls_mod_off_t size_t
#endif

#define SIGTIMER 32
#define SIGCANCEL 33
#define SIGSYNCCALL 34

#define SIGALL_SET ((sigset_t *)(const unsigned long long [2]){ -1,-1 })
#define SIGPT_SET \
	((sigset_t *)(const unsigned long [_NSIG/8/sizeof(long)]){ \
	[sizeof(long)==4] = 3UL<<(32*(sizeof(long)>4)) })
#define SIGTIMER_SET \
	((sigset_t *)(const unsigned long [_NSIG/8/sizeof(long)]){ \
	 0x80000000 })

void *__tls_get_addr(tls_mod_off_t *);
hidden int __init_tp(void *);
hidden void *__copy_tls(unsigned char *);
hidden void __reset_tls();

extern hidden size_t __rseq_align;
extern hidden size_t __rseq_tail;
extern hidden size_t __rseq_tls_reserve;
hidden void __rseq_init_layout(size_t *);
hidden void __rseq_register_main(void);
hidden void __rseq_register_thread(void);
hidden void __rseq_fork_child(void);
hidden void __rseq_unregister_thread(void);

hidden void __membarrier_init(void);
hidden void __dl_thread_cleanup(void);
hidden void __malloc_thread_cleanup(void);
hidden void __testcancel();
hidden void __do_cleanup_push(struct __ptcb *);
hidden void __do_cleanup_pop(struct __ptcb *);
hidden void __pthread_tsd_run_dtors();
hidden void __cxa_thread_run_dtors(void);

hidden void __pthread_key_delete_synccall(void (*)(void *), void *);
hidden int __pthread_key_delete_impl(pthread_key_t);

extern hidden volatile size_t __pthread_tsd_size;
extern hidden void *__pthread_tsd_main[];
extern hidden volatile int __eintr_valid_flag;

hidden int __clone(int (*)(void *), void *, int, void *, ...);
hidden int __set_thread_area(void *);
hidden int __libc_sigaction(int, const struct sigaction *, struct sigaction *);
hidden void __unmapself(void *, size_t);

hidden int __timedwait(volatile int *, int, clockid_t, const struct timespec *, int);
hidden int __timedwait_cp(volatile int *, int, clockid_t, const struct timespec *, int);
hidden void __wait(volatile int *, volatile int *, int, int);
static inline void __wake(volatile void *addr, int cnt, int priv)
{
	if (priv) priv = FUTEX_PRIVATE;
	if (cnt<0) cnt = INT_MAX;
	__syscall(SYS_futex, addr, FUTEX_WAKE|priv, cnt) != -ENOSYS ||
	__syscall(SYS_futex, addr, FUTEX_WAKE, cnt);
}
static inline void __futexwait(volatile void *addr, int val, int priv)
{
	if (priv) priv = FUTEX_PRIVATE;
	__syscall(SYS_futex, addr, FUTEX_WAIT|priv, val, 0) != -ENOSYS ||
	__syscall(SYS_futex, addr, FUTEX_WAIT, val, 0);
}

hidden void __acquire_ptc(void);
hidden void __release_ptc(void);
hidden void __inhibit_ptc(void);

hidden void __tl_lock(void);
hidden void __tl_unlock(void);
hidden void __tl_sync(pthread_t);

extern hidden volatile int __thread_list_lock;

extern hidden volatile int __abort_lock[1];

extern hidden unsigned __default_stacksize;
extern hidden unsigned __default_guardsize;
extern hidden int __default_sigmask_set;
extern hidden sigset_t __default_sigmask;

static inline void __clear_internal_sigs(unsigned long *bits)
{
	const unsigned syms[] = { SIGTIMER, SIGCANCEL, SIGSYNCCALL };
	for (size_t i = 0; i < sizeof syms / sizeof syms[0]; i++) {
		unsigned s = syms[i] - 1;
		bits[s / (8 * sizeof(long))] &= ~(1UL << (s % (8 * sizeof(long))));
	}
}

#if LONG_MAX > 0x7fffffffL
#define DEFAULT_STACK_SIZE (2<<20)
#else
#define DEFAULT_STACK_SIZE (512<<10)
#endif
#define DEFAULT_GUARD_SIZE 8192

#define DEFAULT_STACK_MAX (8<<20)
#define DEFAULT_GUARD_MAX (1<<20)

#define __ATTRP_C11_THREAD ((void*)(uintptr_t)-1)

/* Atomically normalize PTHREAD_ADAPTIVE_MUTEX_INITIALIZER_NP (kind == 3)
 * to PTHREAD_MUTEX_NORMAL on first use. */
static inline void __pthread_mutex_promote(pthread_mutex_t *m)
{
	if (__builtin_expect(__atomic_load_n(&m->_m_type_vi, __ATOMIC_ACQUIRE) == 3, 0))
		a_cas(&m->_m_type_vi, 3, PTHREAD_MUTEX_NORMAL);
}

#endif
