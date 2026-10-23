#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <elf.h>
#include <link.h>
#include "syscall.h"
#include "stdio_chk.h"

static uintptr_t parse_hex(const char *s, const char **endp)
{
	uintptr_t v = 0;
	for (;; s++) {
		unsigned d;
		if (*s >= '0' && *s <= '9') d = *s - '0';
		else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
		else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
		else break;
		v = (v << 4) | d;
	}
	*endp = s;
	return v;
}

static int maps_is_readonly(uintptr_t target, int *found)
{
	int fd = __syscall(SYS_openat, AT_FDCWD, "/proc/self/maps", O_RDONLY|O_CLOEXEC|O_LARGEFILE, 0);
	if (fd < 0) return -1;

	char buf[512];
	size_t len = 0;
	int skip_line = 0;
	int ro = 0;
	*found = 0;

	for (;;) {
		long n = __syscall(SYS_read, fd, buf + len, sizeof buf - 1 - len);
		if (n == -EINTR) continue;
		if (n < 0) break;
		if (n == 0) {
			if (len > 0 && !skip_line) {
				buf[len] = 0;
				const char *q;
				uintptr_t lo = parse_hex(buf, &q);
				if (q > buf && *q == '-') {
					uintptr_t hi = parse_hex(q + 1, &q);
					if (*q == ' ' && q[1] && q[2] && target >= lo && target < hi) {
						*found = 1;
						ro = (q[2] != 'w');
					}
				}
			}
			break;
		}
		len += n;
		buf[len] = 0;

		char *cur = buf;
		for (;;) {
			if (skip_line) {
				char *nl = memchr(cur, '\n', buf + len - cur);
				if (!nl) {
					len = 0;
					break;
				}
				cur = nl + 1;
				skip_line = 0;
				continue;
			}
			char *nl = memchr(cur, '\n', buf + len - cur);
			if (!nl && (size_t)(buf + len - cur) < sizeof buf - 1) {
				size_t rem = buf + len - cur;
				if (rem && cur != buf) memmove(buf, cur, rem);
				len = rem;
				break;
			}
			const char *q;
			uintptr_t lo = parse_hex(cur, &q);
			if (q > cur && *q == '-') {
				uintptr_t hi = parse_hex(q + 1, &q);
				if (*q == ' ' && q[1] && q[2] && target >= lo && target < hi) {
					*found = 1;
					ro = (q[2] != 'w');
					__syscall(SYS_close, fd);
					return ro;
				}
			}
			if (nl) {
				cur = nl + 1;
			} else {
				len = 0;
				skip_line = 1;
				break;
			}
		}
	}
	__syscall(SYS_close, fd);
	return ro;
}

struct phdr_probe {
	uintptr_t target;
	int ro;
};

static int phdr_cb(struct dl_phdr_info *info, size_t size, void *data)
{
	struct phdr_probe *pr = data;
	for (ElfW(Half) i = 0; i < info->dlpi_phnum; i++) {
		const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
		if (ph->p_type != PT_LOAD) continue;
		uintptr_t lo = info->dlpi_addr + ph->p_vaddr;
		uintptr_t hi = lo + ph->p_memsz;
		if (pr->target >= lo && pr->target < hi) {
			pr->ro = !(ph->p_flags & PF_W);
			return 1;
		}
	}
	return 0;
}

hidden int __fmt_is_readonly(const void *addr)
{
	int found = 0;
	int ro = maps_is_readonly((uintptr_t)addr, &found);
	if (ro >= 0 && found) return ro;
	if (ro >= 0 && !found) return 0;

	struct phdr_probe pr = { .target = (uintptr_t)addr, .ro = 0 };
	dl_iterate_phdr(phdr_cb, &pr);
	return pr.ro;
}
