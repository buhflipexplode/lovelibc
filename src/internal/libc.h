#ifndef LIBC_H
#define LIBC_H

#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <limits.h>

struct __locale_map;

struct __locale_struct {
	const struct __locale_map *cat[13];
	const unsigned short *__ctype_b;
	const int32_t *__ctype_tolower;
	const int32_t *__ctype_toupper;
};

struct tls_module {
	struct tls_module *next;
	void *image;
	size_t len, size, align, offset;
};

struct __libc {
	char can_do_threads;
	char threaded;
	char secure;
	char app_has_init;
	void *app_dt_init, *app_dt_fini;
	volatile signed char need_locks;
	int threads_minus_1;
	size_t *auxv;
	struct tls_module *tls_head;
	size_t tls_size, tls_align, tls_cnt;
	size_t page_size;
	struct __locale_struct global_locale;
};

#ifndef PAGE_SIZE
#define PAGE_SIZE libc.page_size
#endif

extern hidden struct __libc __libc;
#define libc __libc

hidden void __init_libc(char **, char *);
hidden void __init_tls(size_t *);
hidden void __init_iplt(size_t *);
hidden void __init_ssp(void *);
hidden void __libc_start_init(void);
hidden void __funcs_on_exit(int);
hidden void __funcs_on_quick_exit(void);
hidden void __libc_exit_fini(void);
hidden void __fork_handler(int, void *[2]);
hidden void __unregister_atfork(void *);
hidden void __unregister_atfork_range(size_t, size_t);
hidden void __cxa_finalize_range(size_t, size_t);
hidden int __has_tls_dtors_in_range(size_t, size_t);

extern hidden size_t __hwcap;
extern hidden size_t __hwcap2, __hwcap3, __hwcap4;
extern hidden size_t __sysinfo;
extern char *__progname, *__progname_full;

extern hidden const char __libc_version[];

hidden void __synccall(void (*)(void *), void *);
hidden int __setxid(int, int, int, int);

_Noreturn void __chk_fail(void);

#endif
