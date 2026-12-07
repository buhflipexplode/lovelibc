#define _BSD_SOURCE
#include <sys/mman.h>
#include "minano_internal.h"

#define MI_HUGE_BUCKET_BITS 6U
#define MI_HUGE_BUCKETS     (1U << MI_HUGE_BUCKET_BITS)
#if MI_PTR_64
#define MI_MAX_HUGE_ALIGN   ((size_t)1 << 46)
#else
#define MI_MAX_HUGE_ALIGN   (SIZE_MAX >> 2)
#endif

hidden size_t __minano_huge_cur_cnt;
hidden size_t __minano_huge_cur_bytes;
hidden size_t __minano_huge_max_cnt;
hidden size_t __minano_huge_max_bytes;
hidden size_t __minano_sys_max_bytes;

static mi_huge_t *g_huge_buckets[MI_HUGE_BUCKETS];
static mi_huge_t *g_free_huge_nodes;

static inline size_t huge_hash(uintptr_t ptr)
{
	return (size_t)(((ptr >> MI_OS_PAGE_SHIFT) * MI_SPLITMIX_GAMMA) >>
		(64U - MI_HUGE_BUCKET_BITS));
}

/* Caller must hold __minano_huge_lock (Rank 4) */
static mi_huge_t *alloc_huge_node_locked(void)
{
	if (!g_free_huge_nodes) {
		void *pg = __mmap(0, MI_OS_PAGE_SIZE, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (pg == MAP_FAILED)
			return 0;
		size_t cnt = MI_OS_PAGE_SIZE / sizeof(mi_huge_t);
		mi_huge_t *arr = (mi_huge_t *)pg;
		for (size_t i = 0; i < cnt; i++) {
			arr[i].next = g_free_huge_nodes;
			g_free_huge_nodes = &arr[i];
		}
	}
	mi_huge_t *n = g_free_huge_nodes;
	g_free_huge_nodes = n->next;
	memset(n, 0, sizeof(*n));
	return n;
}

static mi_huge_t *find_huge_locked(uintptr_t ptr)
{
	size_t b = huge_hash(ptr);
	for (mi_huge_t *cur = g_huge_buckets[b]; cur; cur = cur->next) {
		if (cur->user_ptr == ptr) {
			if (MI_UNLIKELY(cur->cookie != (ptr ^ __minano_secret)))
				a_crash();
			return cur;
		}
	}
	return 0;
}

static void insert_huge_locked(mi_huge_t *n)
{
	size_t b = huge_hash(n->user_ptr);
	n->prev = 0;
	n->next = g_huge_buckets[b];
	if (g_huge_buckets[b])
		g_huge_buckets[b]->prev = n;
	g_huge_buckets[b] = n;
}

static void unlink_huge_bucket_locked(mi_huge_t *n)
{
	size_t b = huge_hash(n->user_ptr);
	if (n->prev)
		n->prev->next = n->next;
	else
		g_huge_buckets[b] = n->next;
	if (n->next)
		n->next->prev = n->prev;
	n->prev = n->next = 0;
}

static void remove_huge_locked(mi_huge_t *n)
{
	unlink_huge_bucket_locked(n);
	n->next = g_free_huge_nodes;
	g_free_huge_nodes = n;
}

hidden __attribute__((__noinline__)) void *__minano_alloc_huge(
	size_t len, size_t align, int zero_req)
{
	if (len >= MI_MAX_ALLOC_SIZE || align > MI_MAX_HUGE_ALIGN) {
		errno = ENOMEM;
		return 0;
	}
	if (!__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE)) {
		mi_seg_lock();
		__minano_global_init();
		mi_seg_unlock();
	}
	size_t req_len = len ? len : 1;
	size_t map_len = mi_align_up(req_len, MI_OS_PAGE_SIZE);
	if (align < MI_OS_PAGE_SIZE)
		align = MI_OS_PAGE_SIZE;
	if (map_len > SIZE_MAX - align) {
		errno = ENOMEM;
		return 0;
	}

	uintptr_t aligned_addr;
	if (align <= MI_OS_PAGE_SIZE) {
		void *raw = __mmap(0, map_len, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (raw == MAP_FAILED)
			return 0;
		aligned_addr = (uintptr_t)raw;
	} else {
		size_t over = map_len + align;
		void *raw = __mmap(0, over, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (raw == MAP_FAILED)
			return 0;
		uintptr_t u = (uintptr_t)raw;
		aligned_addr = mi_align_up(u, align);
		size_t prefix = aligned_addr - u;
		size_t suffix = (u + over) - (aligned_addr + map_len);
		if (prefix)
			__munmap((void *)u, prefix);
		if (suffix)
			__munmap((void *)(aligned_addr + map_len), suffix);
	}

	mi_huge_lock();
	mi_huge_t *node = alloc_huge_node_locked();
	if (!node) {
		mi_huge_unlock();
		__munmap((void *)aligned_addr, map_len);
		return 0;
	}
	node->user_ptr = aligned_addr;
	node->user_size = len;
	node->map_base = aligned_addr;
	node->map_size = map_len;
	node->cookie = aligned_addr ^ __minano_secret;
	insert_huge_locked(node);

	__minano_huge_cur_cnt++;
	__minano_huge_cur_bytes += map_len;
	if (__minano_huge_cur_cnt > __minano_huge_max_cnt)
		__minano_huge_max_cnt = __minano_huge_cur_cnt;
	if (__minano_huge_cur_bytes > __minano_huge_max_bytes)
		__minano_huge_max_bytes = __minano_huge_cur_bytes;
	mi_huge_unlock();

	int pb = __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED);
	if (pb && !zero_req && len)
		memset((void *)aligned_addr, (unsigned char)(pb ^ 0xff), len);
	return (void *)aligned_addr;
}

hidden __attribute__((__noinline__)) void __minano_free_huge(void *p)
{
	uintptr_t v = (uintptr_t)p;
	if (!mi_is_aligned(v, MI_OS_PAGE_SIZE) ||
	    !__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		a_crash();

	mi_huge_lock();
	mi_huge_t *node = find_huge_locked(v);
	if (!node) {
		mi_huge_unlock();
		a_crash();
	}
	uintptr_t mbase = node->map_base;
	size_t msize = node->map_size;
	if (__minano_huge_cur_cnt > 0)
		__minano_huge_cur_cnt--;
	__minano_huge_cur_bytes = __minano_huge_cur_bytes >= msize
		? __minano_huge_cur_bytes - msize : 0;
	remove_huge_locked(node);
	mi_huge_unlock();

	int saved = errno;
	__munmap((void *)mbase, msize);
	errno = saved;
}

hidden __attribute__((__noinline__)) size_t __minano_usable_size_huge(void *p)
{
	uintptr_t v = (uintptr_t)p;
	if (!mi_is_aligned(v, MI_OS_PAGE_SIZE) ||
	    !__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		a_crash();

	mi_huge_lock();
	mi_huge_t *node = find_huge_locked(v);
	if (!node) {
		mi_huge_unlock();
		a_crash();
	}
	size_t sz = node->map_size;
	mi_huge_unlock();
	return sz;
}

hidden __attribute__((__noinline__)) void *__minano_realloc_huge(void *p, size_t n)
{
	uintptr_t v = (uintptr_t)p;
	if (!mi_is_aligned(v, MI_OS_PAGE_SIZE) ||
	    !__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		a_crash();

	mi_huge_lock();
	mi_huge_t *node = find_huge_locked(v);
	if (!node) {
		mi_huge_unlock();
		a_crash();
	}
	size_t old_cap = node->map_size;
	size_t mthresh = __atomic_load_n(&__minano_tune.mmap_threshold, __ATOMIC_RELAXED);
	int stay_huge = (n > MI_MAX_SPAN_OBJ_SIZE ||
	                 (mthresh > 0 && mthresh < MI_MAX_SPAN_OBJ_SIZE && n >= mthresh));

	if (stay_huge) {
		size_t new_map = mi_align_up(n ? n : 1, MI_OS_PAGE_SIZE);
		if (new_map == old_cap) {
			node->user_size = n;
			mi_huge_unlock();
			return p;
		}
		uintptr_t old_base = node->map_base;
		unlink_huge_bucket_locked(node);
		mi_huge_unlock();

		void *moved = __mremap((void *)old_base, old_cap, new_map, MREMAP_MAYMOVE);
		if (moved != MAP_FAILED) {
			mi_huge_lock();
			node->user_ptr = (uintptr_t)moved;
			node->user_size = n;
			node->map_base = (uintptr_t)moved;
			node->map_size = new_map;
			node->cookie = (uintptr_t)moved ^ __minano_secret;
			insert_huge_locked(node);
			__minano_huge_cur_bytes = __minano_huge_cur_bytes >= old_cap
				? __minano_huge_cur_bytes - old_cap + new_map : new_map;
			if (__minano_huge_cur_bytes > __minano_huge_max_bytes)
				__minano_huge_max_bytes = __minano_huge_cur_bytes;
			mi_huge_unlock();
			return moved;
		}

		mi_huge_lock();
		insert_huge_locked(node);
	}
	mi_huge_unlock();

	return __minano_realloc_move(p, n, old_cap);
}

int __malloc_allzerop(void *p)
{
	if (!p || __atomic_load_n(&__minano_perturb, __ATOMIC_RELAXED))
		return 0;
	uintptr_t v = (uintptr_t)p;
	if (!mi_is_aligned(v, MI_OS_PAGE_SIZE) ||
	    !__atomic_load_n(&__minano_init_done, __ATOMIC_ACQUIRE))
		return 0;
	if (mi_seg_bmap_test(v))
		return 0;
	mi_huge_lock();
	int is_huge = (find_huge_locked(v) != 0);
	mi_huge_unlock();
	return is_huge;
}
