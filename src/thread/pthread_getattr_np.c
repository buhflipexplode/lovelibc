#define _GNU_SOURCE
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#include "pthread_impl.h"
#include "libc.h"

static int parse_maps_range(const char *line, uintptr_t *start, uintptr_t *end)
{
	uintptr_t a = 0, b = 0;
	const char *p = line;
	unsigned d;

	while (*p) {
		if ((unsigned)(*p - '0') < 10U) d = *p - '0';
		else if ((unsigned)((*p | 32) - 'a') < 6U) d = (*p | 32) - 'a' + 10U;
		else break;
		a = (a << 4) | d;
		p++;
	}
	if (p == line || *p != '-')
		return 0;
	p++;
	const char *q = p;
	while (*p) {
		if ((unsigned)(*p - '0') < 10U) d = *p - '0';
		else if ((unsigned)((*p | 32) - 'a') < 6U) d = (*p | 32) - 'a' + 10U;
		else break;
		b = (b << 4) | d;
		p++;
	}
	if (p == q || *p != ' ')
		return 0;
	*start = a;
	*end = b;
	return 1;
}

static int match_maps_line(const char *line, uintptr_t target, uintptr_t *prev_end,
	uintptr_t *top_out, size_t *mapped_out, size_t *avail_out)
{
	uintptr_t s = 0, e = 0;
	if (!parse_maps_range(line, &s, &e))
		return 0;
	if (s <= target && target < e) {
		*top_out = e;
		*mapped_out = (size_t)(e - s);
		*avail_out = (e > *prev_end + PAGE_SIZE)
			? (size_t)(e - *prev_end - PAGE_SIZE)
			: (size_t)(e - s);
		return 1;
	}
	if (e <= target)
		*prev_end = e;
	return 0;
}

/* Locate the main thread's stack VMA in /proc/self/maps and compute how far
 * it can grow downward toward the preceding VMA (leaving a 1-page guard gap).
 * Unlike mremap probing, this reports the full growable stack span expected by
 * language runtimes and sanitizers before stack pages are faulted in. */
static int query_proc_stack(uintptr_t probe, uintptr_t *top_out, size_t *mapped_out, size_t *avail_out)
{
	int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 0;

	char buf[512];
	size_t fill = 0;
	int skip_eol = 0, found = 0;
	uintptr_t prev_end = 0;
	uintptr_t target = probe ? probe - 1 : (uintptr_t)&fd;

	for (;;) {
		ssize_t n = read(fd, buf + fill, sizeof buf - 1 - fill);
		if (n < 0) {
			if (errno == EINTR) continue;
			break;
		}
		fill += (size_t)n;
		buf[fill] = 0;

		char *cur = buf;
		for (;;) {
			char *nl = memchr(cur, '\n', (size_t)(buf + fill - cur));
			if (!nl) {
				if (n == 0 && *cur && !skip_eol)
					found = match_maps_line(cur, target, &prev_end, top_out, mapped_out, avail_out);
				break;
			}
			*nl = 0;
			if (!skip_eol && match_maps_line(cur, target, &prev_end, top_out, mapped_out, avail_out)) {
				found = 1;
				break;
			}
			skip_eol = 0;
			cur = nl + 1;
		}
		if (found || n == 0)
			break;

		size_t rem = (size_t)(buf + fill - cur);
		if (rem >= sizeof buf - 1) {
			skip_eol = 1;
			fill = 0;
		} else {
			memmove(buf, cur, rem);
			fill = rem;
		}
	}

	close(fd);
	return found;
}

int pthread_getattr_np(pthread_t t, pthread_attr_t *a)
{
	int saved_errno = errno;
	*a = (pthread_attr_t){0};
	a->_a_detach = t->detach_state>=DT_DETACHED;
	a->_a_guardsize = t->guard_size;
	if (t->stack) {
		a->_a_stackaddr = (uintptr_t)t->stack;
		a->_a_stacksize = t->stack_size;
	} else {
		char *p = (void *)libc.auxv;
		uintptr_t top = 0;
		size_t mapped = 0, avail = 0;
		p += -(uintptr_t)p & PAGE_SIZE-1;
		if (query_proc_stack((uintptr_t)p, &top, &mapped, &avail)) {
			struct rlimit rl;
			size_t want = sizeof(void *) >= 8 ? (8UL << 20) : (2UL << 20);
			if (getrlimit(RLIMIT_STACK, &rl) == 0
			    && rl.rlim_cur != RLIM_INFINITY && rl.rlim_cur > 0) {
				want = rl.rlim_cur < SIZE_MAX ? (size_t)rl.rlim_cur : want;
			}
			size_t sz = want & -(size_t)PAGE_SIZE;
			if (sz > avail) sz = avail & -(size_t)PAGE_SIZE;
			if (sz < mapped) sz = mapped & -(size_t)PAGE_SIZE;
			if (sz < PAGE_SIZE) sz = PAGE_SIZE;
			a->_a_stackaddr = top;
			a->_a_stacksize = sz;
		} else {
			size_t l = PAGE_SIZE;
			a->_a_stackaddr = (uintptr_t)p;
			while (mremap(p-l-PAGE_SIZE, PAGE_SIZE, 2*PAGE_SIZE, 0)==MAP_FAILED && errno==ENOMEM)
				l += PAGE_SIZE;
			a->_a_stacksize = l;
		}
	}
	errno = saved_errno;
	return 0;
}
