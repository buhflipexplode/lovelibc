#include <elf.h>
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
#include "syscall.h"
#include "atomic.h"
#include "libc.h"

static void dummy(void) {}
weak_alias(dummy, _init);

extern weak hidden void (*const __preinit_array_start)(void), (*const __preinit_array_end)(void);
extern weak hidden void (*const __init_array_start)(void), (*const __init_array_end)(void);

static void dummy1(void *p) {}
weak_alias(dummy1, __init_ssp);

void *__libc_stack_end = 0;

#define AUX_CNT 38

static int libc_started;
static int start_init_done;
static int start_argc;
static char **start_argv;

#ifdef __GNUC__
__attribute__((__noinline__))
#endif
void __init_libc(char **envp, char *pn)
{
	size_t i, *auxv, aux[AUX_CNT];
	/* Volatile loop prevents lowering to memset before __init_iplt resolves
	 * IFUNC relocations in static / static-PIE executables. */
	for (i=0; i<AUX_CNT; i++) ((volatile size_t *)aux)[i] = 0;
	__environ = envp;
	for (i=0; envp[i]; i++);
	libc.auxv = auxv = (void *)(envp+i+1);
	for (i=0; auxv[i]; i+=2) if (auxv[i]<AUX_CNT) aux[auxv[i]] = auxv[i+1];
	__hwcap = aux[AT_HWCAP];
	__hwcap2 = aux[AT_HWCAP2];
	__hwcap3 = aux[AT_HWCAP3];
	__hwcap4 = aux[AT_HWCAP4];
	if (aux[AT_SYSINFO]) __sysinfo = aux[AT_SYSINFO];
	libc.page_size = aux[AT_PAGESZ];

	if (!pn) pn = (void*)aux[AT_EXECFN];
	if (!pn) pn = "";
	__progname = __progname_full = pn;
	for (i=0; pn[i]; i++) if (pn[i]=='/') __progname = pn+i+1;

	__init_iplt(aux);
	__init_tls(aux);
	__init_ssp((void *)aux[AT_RANDOM]);

	if (aux[AT_UID]==aux[AT_EUID] && aux[AT_GID]==aux[AT_EGID]
		&& !aux[AT_SECURE]) return;

	struct pollfd pfd[3] = { {.fd=0}, {.fd=1}, {.fd=2} };
	int r =
#ifdef SYS_poll
	__syscall(SYS_poll, pfd, 3, 0);
#else
	__syscall(SYS_ppoll, pfd, 3, &(struct timespec){0}, 0, _NSIG/8);
#endif
	if (r<0) a_crash();
	for (i=0; i<3; i++) if (pfd[i].revents&POLLNVAL)
		if (__sys_open("/dev/null", O_RDWR)<0)
			a_crash();
	libc.secure = 1;
}

static void libc_start_init(void)
{
	if (start_init_done) return;
	start_init_done = 1;
	/* ELF preinit_array and init_array entries receive (argc, argv, envp). */
	uintptr_t p = (uintptr_t)&__preinit_array_start;
	for (; p<(uintptr_t)&__preinit_array_end; p+=sizeof(void(*)()))
		((void (*)(int, char **, char **))(*(void (**)(void))p))(start_argc, start_argv, __environ);
	if (!libc.app_has_init) {
		_init();
		uintptr_t a = (uintptr_t)&__init_array_start;
		for (; a<(uintptr_t)&__init_array_end; a+=sizeof(void(*)()))
			((void (*)(int, char **, char **))(*(void (**)(void))a))(start_argc, start_argv, __environ);
	}
}

weak_alias(libc_start_init, __libc_start_init);

typedef int lsm2_fn(int (*)(int,char **,char **), int, char **,
	int (*)(int,char **,char **), void (*)(void), void (*)(void));
static lsm2_fn libc_start_main_stage2;

int __libc_start_main(int (*main)(int,char **,char **), int argc, char **argv,
	int (*init)(int,char **,char **), void (*fini)(void),
	void (*rtld_fini)(void), void *stack_end)
{
	if (!__libc_stack_end) {
		if (stack_end)
			__libc_stack_end = stack_end;
		else
			__libc_stack_end = (void *)(argv - 1);
	}

	if (!libc_started) {
		char **envp = argv + argc + 1;
		libc_started = 1;
		/* External linkage, and explicit noinline attribute if available,
		 * are used to prevent the stack frame used during init from
		 * persisting for the entire process lifetime. */
		__init_libc(envp, argv[0]);
	}

	/* Barrier against hoisting application code or anything using ssp
	 * or thread pointer prior to its initialization above. */
	lsm2_fn *stage2 = libc_start_main_stage2;
	__asm__ ( "" : "+r"(stage2) : : "memory" );
	return stage2(main, argc, argv, init, fini, rtld_fini);
}

static int libc_start_main_stage2(int (*main)(int,char **,char **), int argc, char **argv,
	int (*init)(int,char **,char **), void (*fini)(void), void (*rtld_fini)(void))
{
	/* Distinguish three crt1 startup conventions:
	 *   1. Modern crt1 passes init == NULL: libc runs DT_INIT + DT_INIT_ARRAY.
	 *   2. Upstream musl crt1 passes _init (== app_dt_init): _init only runs
	 *      DT_INIT, so libc_start_init must still run DT_INIT_ARRAY.
	 *   3. Legacy foreign crt1 passes __libc_csu_init (csu_init == 1), which
	 *      walks DT_INIT + DT_INIT_ARRAY itself when called below. */
	int csu_init = init && (void *)init != libc.app_dt_init && (void *)init != (void *)_init;
	int csu_fini = fini && (void *)fini != libc.app_dt_fini;

	if (rtld_fini) atexit(rtld_fini);
	if (csu_fini) atexit(fini);

	start_argc = argc;
	start_argv = argv;
	libc.app_has_init = csu_init;
	__libc_start_init();
	if (csu_init)
		init(argc, argv, __environ);

	/* Pass control to the application */
	exit(main(argc, argv, __environ));
	return 0;
}
