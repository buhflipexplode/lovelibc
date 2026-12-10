#!/bin/sh
# End-to-end ABI, symbol, header-hygiene, wrapper, and runtime verification suite
# for an installed lovelibc sysroot.
set -eu

# ----------------------------------------------------------------------------
# Section 1: Prefix Validation, Helpers, & Toolchain Discovery
# ----------------------------------------------------------------------------

die() {
	printf "verify-compat: %s\n" "$*" >&2
	exit 1
}

PREFIX="${1:-${LOVELIBC_PREFIX:-/usr/local/musl}}"
LIB="$PREFIX/lib"
INC="$PREFIX/include"
LIBC="$LIB/libc.so"
LIBA="$LIB/libc.a"

if [ ! -f "$LIBC" ] || [ ! -f "$LIBA" ] || [ ! -f "$INC/dlfcn.h" ]; then
	die "invalid install prefix: $PREFIX"
fi

NM_TOOL=""
if command -v llvm-nm >/dev/null 2>&1; then
	NM_TOOL="llvm-nm"
elif command -v nm >/dev/null 2>&1; then
	NM_TOOL="nm"
else
	die "nm or llvm-nm required"
fi

READELF_TOOL=""
if command -v llvm-readelf >/dev/null 2>&1; then
	READELF_TOOL="llvm-readelf"
elif command -v readelf >/dev/null 2>&1; then
	READELF_TOOL="readelf"
fi

ARCH="unknown"
if [ -n "$READELF_TOOL" ]; then
	MACH="$("$READELF_TOOL" -h "$LIBC" 2>/dev/null | awk -F: '/Machine:/ {print $2}')"
else
	MACH="$(uname -m)"
fi

case "$MACH" in
	*AArch64*|*aarch64*) ARCH="aarch64" ;;
	*X86-64*|*x86_64*)   ARCH="x86_64" ;;
	*80386*|*i386*)      ARCH="i386" ;;
esac

WORK_TMP="$(mktemp -d)"
trap 'rm -rf "$WORK_TMP"' EXIT INT TERM HUP

musl_cc() {
	"$PREFIX/bin/musl-clang" "$@"
}

lovelibc_cc() {
	"$PREFIX/bin/lovelibc-clang" "$@"
}

run_dyn() {
	"$LIBC" "$@"
}

expect_line() {
	_exp="$1"
	shift
	"$@" | grep -qx "$_exp" || die "expected '$_exp' from: $*"
}

assert_compat_sonames() {
	_dir="$1"
	_kind="$2"
	for _sl in libc.so.6 libm.so.6 libpthread.so.0 libdl.so.2 librt.so.1 libresolv.so.2 libmvec.so.1 libanl.so.1 libcrypt.so.1; do
		if [ ! -L "$_dir/$_sl" ] || [ ! -e "$_dir/$_sl" ]; then
			die "broken $_kind link $_sl ($ARCH)"
		fi
	done
}

# ----------------------------------------------------------------------------
# Section 2: Exported ABI Symbol, SONAME, & IFUNC Verification
# ----------------------------------------------------------------------------

DYNSYMS="$($NM_TOOL -D --defined-only "$LIBC" | awk '{print $NF}')"
ARCHSYMS="$($NM_TOOL --defined-only "$LIBA" 2>/dev/null | awk '{print $NF}')"

check_sym() {
	sym="$1"
	printf "%s\n" "$DYNSYMS" | grep -qx "$sym" || die "missing $sym in $LIBC"
	printf "%s\n" "$ARCHSYMS" | grep -qx "$sym" || die "missing $sym in $LIBA"
}

for sym in \
	_dl_find_object __libc_single_threaded __pthread_key_create \
	__open_2 __open64_2 __openat_2 __openat64_2 \
	__syslog_chk __vsyslog_chk \
	arc4random arc4random_buf arc4random_uniform \
	closefrom free_sized free_aligned_sized \
	strtof128 strtof128_l strfromf128 \
	parse_printf_format __res_state res_ninit res_nclose \
	__gnu_strerror_r gamma gammaf gammal \
	pthread_rwlockattr_setkind_np pthread_attr_setaffinity_np \
	__pthread_register_cancel pkey_get epoll_pwait2 fspick \
	__cxa_at_quick_exit wcslcpy obstack_printf \
	scandirat getttyent getpwent_r getprotobyname_r \
	logf128 cabsf128 j0l __monstartup monstartup moncontrol _mcleanup \
	roundeven roundevenf roundevenl roundevenf128 \
	feenableexcept fedisableexcept fegetexcept \
	register_printf_specifier register_printf_function \
	register_printf_modifier register_printf_type \
	sigabbrev_np sigdescr_np _nl_msg_cat_cntr \
	xdr_int xdr_string xdrmem_create xdr_sizeof \
	rpmatch mtrace muntrace mcheck mcheck_pedantic mcheck_check_all mprobe \
	re_syntax_options re_set_syntax re_compile_pattern re_compile_fastmap \
	re_search re_search_2 re_match re_match_2 re_set_registers \
	memcpy memmove memset strlen getcpu \
	__open __close __read __lseek __res_search \
	_dl_get_tls_static_info gnu_dev_major gnu_dev_minor gnu_dev_makedev \
	process_mrelease \
	strtol_l strtoul_l strtoll_l strtoull_l \
	__libc_malloc __libc_calloc __libc_realloc __libc_free __libc_memalign \
	posix_spawn_file_actions_addchdir posix_spawn_file_actions_addfchdir \
	mseal timespec_get timespec_getres umaxabs \
	memset_explicit __memset_explicit_chk memalignment \
	fromfp fromfpf fromfpl fromfpf128 \
	ufromfp ufromfpf ufromfpl ufromfpf128 \
	fromfpx fromfpxf fromfpxl fromfpxf128 \
	ufromfpx ufromfpxf ufromfpxl ufromfpxf128 \
	__fromfp_int __fromfpf_int __fromfpl_int __fromfpf128_int \
	__ufromfp_int __ufromfpf_int __ufromfpl_int __ufromfpf128_int \
	__fromfpx_int __fromfpxf_int __fromfpxl_int __fromfpxf128_int \
	__ufromfpx_int __ufromfpxf_int __ufromfpxl_int __ufromfpxf128_int \
	cfgetobaud cfgetibaud cfsetobaud cfsetibaud cfsetbaud \
	getdents64 execveat \
	setsgent endsgent getsgent getsgnam sgetsgent fgetsgent putsgent \
	getsgent_r getsgnam_r sgetsgent_r fgetsgent_r \
	__obstack_printf_chk __obstack_vprintf_chk __cmsg_nxthdr \
	glob_pattern_p ntp_gettime ntp_gettimex ntp_adjtime \
	login logout logwtmp \
	setnetgrent endnetgrent getnetgrent getnetgrent_r innetgr \
	setrpcent endrpcent getrpcent getrpcbyname getrpcbynumber \
	getrpcent_r getrpcbyname_r getrpcbynumber_r \
	ruserok ruserok_af iruserok iruserok_af \
	__gnu_basename __xpg_basename \
	isinff isnanf \
	isinf isnan isinfl isnanl \
	qecvt qfcvt qgcvt \
	rcmd rcmd_af clntunix_create \
	__nss_configure_lookup __ptsname_r_chk getpt \
	fgetpwent_r fgetspent_r getutmpx getutmp group_member \
	on_exit __sigsetjmp \
	__atan2_finite __pow_finite __exp_finite __log_finite __sqrt_finite \
	strtoq strtouq __res_query dn_expand \
	getaddrinfo_a gai_error gai_cancel gai_suspend
do
	check_sym "$sym"
done

printf "%s\n" "$DYNSYMS" | grep -qx "_r_debug" || die "missing _r_debug in $LIBC"

if [ -n "$READELF_TOOL" ]; then
	"$READELF_TOOL" -d "$LIBC" | grep -qE "\(SONAME\).*\[libc\.so\]" || \
		die "missing DT_SONAME libc.so in $LIBC"
fi

if [ "$ARCH" = "i386" ]; then
	check_sym "__pthread_clockjoin_np_time64"
	check_sym "__timespec_getres_time64"
	for t64sym in \
		__gettimeofday64 __select64 __futimens64 __nanosleep64 \
		__clock_getres64 __pthread_cond_timedwait64 __fcntl_time64 \
		__ioctl_time64 __getsockopt64 __setsockopt64 __recvmsg64 \
		__sendmsg64 __prctl_time64 __stat64_time64 __fstat64_time64 \
		__lstat64_time64 __fstatat64_time64 __getrusage64 __shmctl64 \
		__divdi3 __udivdi3 __moddi3 __umoddi3 \
		__register_frame __deregister_frame \
		__rlim32_getrlimit __rlim32_setrlimit \
		__xstat __lxstat __fxstat __fxstatat \
		__abi32_stat __abi32_lstat __abi32_fstat __abi32_fstatat \
		__abi32_statfs __abi32_fstatfs __abi32_statvfs __abi32_fstatvfs \
		__abi32_ftruncate __abi32_lseek __abi32_mmap
	do
		check_sym "$t64sym"
	done
else
	check_sym "pthread_clockjoin_np"
fi

if [ "$ARCH" = "x86_64" ]; then
	check_sym "_ZGVbN2v_sin"
	check_sym "_ZGVdN4v_sin"
	if [ -n "$READELF_TOOL" ]; then
		DYNSYM_INFO="$("$READELF_TOOL" -Ws "$LIBC" 2>/dev/null)"
		for isym in memcpy memmove memset strlen; do
			printf "%s\n" "$DYNSYM_INFO" | grep -qE "IFUNC.* ${isym}(@|$)" || \
				die "expected IFUNC symbol $isym in $LIBC"
		done
	fi
elif [ "$ARCH" = "aarch64" ]; then
	check_sym "_ZGVnN2v_sin"
	check_sym "_ZGVnN4v_cosf"
fi

# ----------------------------------------------------------------------------
# Section 3: Compatibility & Coexistence Symlink Layout Checks
# ----------------------------------------------------------------------------

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ABS_LIBC="$(CDPATH= cd -- "$(dirname -- "$LIBC")" && pwd)/$(basename -- "$LIBC")"
if [ "$ARCH" != "unknown" ] && [ -x "$SCRIPT_DIR/install-compat-links.sh" ]; then
	LINKS_TMP="$WORK_TMP/links"
	mkdir -p "$LINKS_TMP/lib"
	ln -s "$ABS_LIBC" "$LINKS_TMP/lib/libc.so"
	ln -s "/usr/lib/libc.so" "$LINKS_TMP/lib/ld-lovelibc-${ARCH}.so.1"
	DESTDIR="$LINKS_TMP" ARCH="$ARCH" LIBDIR="/lib" LOADER_DIR="" sh "$SCRIPT_DIR/install-compat-links.sh"
	assert_compat_sonames "$LINKS_TMP/lib" "compat"
	test "$(readlink "$LINKS_TMP/lib/ld-lovelibc-${ARCH}.so.1")" = "libc.so"
	if [ -L "$PREFIX/lib/ld-lovelibc-${ARCH}.so.1" ]; then
		case "$(readlink "$PREFIX/lib/ld-lovelibc-${ARCH}.so.1")" in
			/*) die "installed ld-lovelibc-${ARCH}.so.1 symlink is absolute" ;;
		esac
		test -e "$PREFIX/lib/ld-lovelibc-${ARCH}.so.1" || die "broken ld-lovelibc-${ARCH}.so.1 in $PREFIX/lib"
	fi
	case "$ARCH" in
		x86_64)  test -L "$LINKS_TMP/lib64/ld-linux-x86-64.so.2" && test -e "$LINKS_TMP/lib64/ld-linux-x86-64.so.2" ;;
		aarch64) test -L "$LINKS_TMP/lib/ld-linux-aarch64.so.1" && test -e "$LINKS_TMP/lib/ld-linux-aarch64.so.1" ;;
		i386)    test -L "$LINKS_TMP/lib/ld-linux.so.2" && test -e "$LINKS_TMP/lib/ld-linux.so.2" ;;
	esac

	COEX_TMP="$WORK_TMP/coex"
	mkdir -p "$COEX_TMP/usr/lib/lovelibc/lib"
	ln -s "$ABS_LIBC" "$COEX_TMP/usr/lib/lovelibc/lib/libc.so"
	DESTDIR="$COEX_TMP" ARCH="$ARCH" LIBDIR="/usr/lib/lovelibc/lib" SYSLIBDIR="/lib" sh "$SCRIPT_DIR/install-compat-links.sh" --coexist
	assert_compat_sonames "$COEX_TMP/usr/lib/lovelibc/lib" "coexist"
	test -L "$COEX_TMP/lib/ld-lovelibc-${ARCH}.so.1" && test -e "$COEX_TMP/lib/ld-lovelibc-${ARCH}.so.1"
	test -f "$COEX_TMP/etc/ld-lovelibc-${ARCH}.path"
	test ! -e "$COEX_TMP/lib/ld-musl-${ARCH}.so.1"
	test ! -e "$COEX_TMP/lib64/ld-linux-x86-64.so.2"
	test ! -e "$COEX_TMP/lib/ld-linux-aarch64.so.1"
	test ! -e "$COEX_TMP/lib/ld-linux.so.2"

	MERGED_TMP="$WORK_TMP/merged"
	mkdir -p "$MERGED_TMP/usr/lib/lovelibc/lib"
	ln -s usr/lib "$MERGED_TMP/lib"
	ln -s "$ABS_LIBC" "$MERGED_TMP/usr/lib/lovelibc/lib/libc.so"
	DESTDIR="$MERGED_TMP" ARCH="$ARCH" LIBDIR="/usr/lib/lovelibc/lib" SYSLIBDIR="/lib" sh "$SCRIPT_DIR/install-compat-links.sh" --coexist
	test -L "$MERGED_TMP/lib/ld-lovelibc-${ARCH}.so.1" && test -e "$MERGED_TMP/lib/ld-lovelibc-${ARCH}.so.1"
	test "$(readlink "$MERGED_TMP/lib/ld-lovelibc-${ARCH}.so.1")" = "lovelibc/lib/libc.so"
fi

# ----------------------------------------------------------------------------
# Section 4: Strict C11 / C++20 Header Namespace Hygiene
# ----------------------------------------------------------------------------

if [ -x "$PREFIX/bin/musl-clang" ]; then
	HDR_TMPD="$WORK_TMP/hdr"
	mkdir -p "$HDR_TMPD"
	cat > "$HDR_TMPD/key_t_test.c" <<'EOF'
#include <stdlib.h>
key_t verify_key_t = (key_t)1;
EOF
	musl_cc -D_GNU_SOURCE -std=c11 -Wall -Wextra -Werror -Qunused-arguments -c "$HDR_TMPD/key_t_test.c" -o "$HDR_TMPD/key_t_gnu.o"
	if musl_cc -std=c11 -c "$HDR_TMPD/key_t_test.c" -o "$HDR_TMPD/key_t_c11.o" >/dev/null 2>&1; then
		die "stdlib.h exposed key_t under -std=c11 ($ARCH)"
	fi
fi

if command -v clang++ >/dev/null 2>&1; then
	CXX_TARGET=""
	case "$ARCH" in
		x86_64)  CXX_TARGET="--target=x86_64-linux-musl" ;;
		i386)    CXX_TARGET="--target=i386-linux-musl" ;;
		aarch64) CXX_TARGET="--target=aarch64-linux-musl" ;;
	esac
	CXX_HDR_TMPD="$WORK_TMP/cxx_hdr"
	mkdir -p "$CXX_HDR_TMPD"
	cat > "$CXX_HDR_TMPD/isoc23_stdlib.cpp" <<'EOF'
#include <stdlib.h>
long test_isoc23_cxx(const char *s) {
	return strtol(s, NULL, 10)
		+ (long)strtoul(s, NULL, 10)
		+ (long)strtoll(s, NULL, 10)
		+ (long)strtoull(s, NULL, 10);
}
EOF
	clang++ $CXX_TARGET -D_ISOC23_SOURCE -std=c++20 -nostdinc -nostdinc++ -isystem "$INC" -Wall -Wextra -Werror -fsyntax-only "$CXX_HDR_TMPD/isoc23_stdlib.cpp"
fi

# ----------------------------------------------------------------------------
# Section 5: Native x86_64 Dynamic & Static Runtime Smoke Suite
# ----------------------------------------------------------------------------

HOST_ARCH="$(uname -m)"
RUN_NATIVE=0
if [ "$ARCH" = "x86_64" ] && [ "$HOST_ARCH" = "x86_64" ] && [ -x "$PREFIX/bin/musl-clang" ]; then
	RUN_NATIVE=1
fi

if [ "$RUN_NATIVE" -eq 1 ]; then
	TMPD="$WORK_TMP/native"
	mkdir -p "$TMPD"

	# 5.1 Core ABI, Fortify, Threading, Math, Regex, & Syscall Smoke (dyn + static)
	cat > "$TMPD/smoke.c" <<'EOF'
#define _GNU_SOURCE
#define _ISOC23_SOURCE
#define _ISOC2Y_SOURCE
#define __STDC_WANT_IEC_60559_TYPES_EXT__ 1
#include <assert.h>
#include <complex.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fenv.h>
#include <iconv.h>
#include <inttypes.h>
#include <link.h>
#include <locale.h>
#include <math.h>
#include <mcheck.h>
#include <netdb.h>
#include <nss.h>
#include <obstack.h>
#include <printf.h>
#include <pthread.h>
#include <pwd.h>
#include <regex.h>
#include <resolv.h>
#include <rpc/types.h>
#include <rpc/xdr.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/single_threaded.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
_Static_assert(W_EXITCODE(42, 0) == (42 << 8) && W_EXITCODE(0, 9) == 9 &&
               W_STOPCODE(19) == ((19 << 8) | 0x7f) && WCOREFLAG == 0x80,
               "sys/wait.h W_EXITCODE/W_STOPCODE/WCOREFLAG mismatch");
#include <time.h>
#include <ttyent.h>
#include <unistd.h>
#include <wchar.h>

#if defined(pread64) || defined(pwrite64)
#error "pread64/pwrite64 must be prototypes, not macros"
#endif

#ifndef __STDC_ISO_10646__
#error "__STDC_ISO_10646__ must be defined after <wchar.h>"
#endif

extern void *__libc_stack_end;
extern int __pthread_key_create(pthread_key_t *, void (*)(void *));
extern double gamma(double);
extern void __monstartup(unsigned long, unsigned long);
extern void monstartup(unsigned long, unsigned long);
extern void moncontrol(int);
extern void _mcleanup(void);
extern void _dl_get_tls_static_info(size_t *, size_t *);
extern void *__libc_malloc(size_t);
extern void *__libc_calloc(size_t, size_t);
extern void *__libc_realloc(void *, size_t);
extern void __libc_free(void *);
extern void *__libc_memalign(size_t, size_t);

static void *obs_alloc(size_t n) { return malloc(n); }
static void obs_free(void *p) { free(p); }
#define obstack_chunk_alloc obs_alloc
#define obstack_chunk_free obs_free

static int custom_printf_z(FILE *stream, const struct printf_info *info, const void *const *args) {
	int v = **(const int *const *)args;
	(void)info;
	return fprintf(stream, "<%d>", v);
}
static int custom_printf_z_arginfo(const struct printf_info *info, size_t n, int *argtypes, int *size) {
	(void)info; (void)size;
	if (n > 0) argtypes[0] = PA_INT;
	return 1;
}

static int clone_tls_fn(void *arg) {
	*(volatile int *)arg = 1;
	return 0;
}

static void check_robust_list_init(void) {
	void *head = NULL;
	size_t rlen = 0;
	assert(syscall(SYS_get_robust_list, 0, &head, &rlen) == 0);
	assert(head != NULL && rlen == 3 * sizeof(long));
	long off = *(const long *)((const char *)head + sizeof(void *));
	assert(off == -(long)(sizeof(void *) == 8 ? 32 : 20));
	assert(*(void *const *)((const char *)head - sizeof(void *)) == head);
}

static void *thr_tcb_fn(void *arg) {
	pthread_barrier_t *bar = (pthread_barrier_t *)arg;
#ifdef __x86_64__
	void *self_10 = NULL;
	__asm__("mov %%fs:0x10,%0" : "=r"(self_10));
	assert(self_10 == (void *)pthread_self());
#endif
	check_robust_list_init();
	pthread_barrier_wait(bar);
	return NULL;
}

static void *thr_fn(void *arg) {
	(void)arg;
	assert(__libc_single_threaded == 0);
	return NULL;
}

int main(void) {
#ifndef STATIC_BUILD
	assert(_r_debug.r_map != NULL);
	void *hmvec = dlopen("libmvec.so.1", RTLD_LAZY);
	assert(hmvec != NULL);
	assert(dlclose(hmvec) == 0);
	void *hres = dlopen("libresolv.so.2", RTLD_LAZY);
	assert(hres != NULL);
	assert(dlclose(hres) == 0);
#endif
	struct dl_find_object fo;
	assert(_dl_find_object((void *)&main, &fo) == 0);
	assert(fo.dlfo_eh_frame != NULL);

	assert(__libc_single_threaded == 1);
	pthread_key_t k;
	assert(__pthread_key_create(&k, NULL) == 0);
	assert(__libc_single_threaded == 1);

	uint32_t r = arc4random_uniform(100);
	assert(r < 100);

	void *p = malloc(32);
	free_sized(p, 32);

	_Float128 x = strtof128("2.5", NULL);
	char buf[32];
	assert(strfromf128(buf, sizeof buf, "%.2f", x) == 4);
	assert(buf[0] == '2' && buf[2] == '5');

	int ptypes[4] = {0};
	assert(parse_printf_format("%d %s", 4, ptypes) == 2);
	assert(ptypes[0] == PA_INT && ptypes[1] == PA_STRING);

	struct __res_state st;
	assert(res_ninit(&st) == 0);
	res_nclose(&st);

	assert(fabs(gamma(5.0) - lgamma(5.0)) < 1e-12);

	assert(__libc_stack_end != NULL);
	__monstartup(0, 0);
	monstartup(0, 0);
	moncontrol(0);
	moncontrol(1);
	_mcleanup();

	pthread_rwlockattr_t rwa;
	int rwkind = -1;
	assert(pthread_rwlockattr_init(&rwa) == 0);
	assert(pthread_rwlockattr_setkind_np(&rwa, PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP) == 0);
	assert(pthread_rwlockattr_getkind_np(&rwa, &rwkind) == 0);
	assert(rwkind == PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP);
	pthread_rwlockattr_destroy(&rwa);

	int ep = epoll_create1(0);
	assert(ep >= 0);
	struct epoll_event ev;
	struct timespec epts = {0, 1000000};
	assert(epoll_pwait2(ep, &ev, 1, &epts, NULL) == 0);
	close(ep);

	wchar_t wbuf[16];
	assert(wcslcpy(wbuf, L"ab", 16) == 2);
	assert(wcslcat(wbuf, L"c", 16) == 3);

	struct obstack obs;
	obstack_init(&obs);
	assert(obstack_printf(&obs, "n=%d", 7) == 3);
	obstack_1grow(&obs, '\0');
	assert(strcmp((char *)obstack_finish(&obs), "n=7") == 0);
	obstack_free(&obs, NULL);

	struct protoent pr, *prp = NULL;
	char nbuf[1024];
	assert(getprotobyname_r("tcp", &pr, nbuf, sizeof nbuf, &prp) == 0 && prp && pr.p_proto == 6);

	assert(fabsf128(logf128(1.0Q)) < 1e-30Q);
	assert(fabsf128(cabsf128(CMPLXF128(3.0Q, 4.0Q)) - 5.0Q) < 1e-30Q);
	assert(fabsl(j0l(0.0L) - 1.0L) < 1e-15L);

	assert(setlocale(LC_CTYPE, "C.UTF-8") != NULL);
	const char *ls = setlocale(LC_ALL, NULL);
	assert(ls && setlocale(LC_ALL, ls) != NULL);
	iconv_t ic = iconv_open("WCHAR_T//TRANSLIT", "UTF-8");
	assert(ic != (iconv_t)-1);
	iconv_close(ic);

	pthread_t th;
	assert(pthread_create(&th, NULL, thr_fn, NULL) == 0);
	struct timespec jts;
	assert(clock_gettime(CLOCK_MONOTONIC, &jts) == 0);
	jts.tv_sec += 5;
	assert(pthread_clockjoin_np(th, NULL, CLOCK_MONOTONIC, &jts) == 0);
	assert(__libc_single_threaded == 0);

	assert(roundeven(2.5) == 2.0 && roundeven(3.5) == 4.0);
	assert(roundevenf(2.5f) == 2.0f && roundevenl(3.5L) == 4.0L);
	assert(roundevenf128(2.5Q) == 2.0Q);
	assert(fegetexcept() >= 0);
	assert(fedisableexcept(FE_DIVBYZERO) >= 0);

	assert(register_printf_specifier('Z', custom_printf_z, custom_printf_z_arginfo) == 0);
	char pbuf[32];
	assert(snprintf(pbuf, sizeof pbuf, "%Z", 42) == 4);
	assert(strcmp(pbuf, "<42>") == 0);

	char xbuf[16];
	XDR xdrs;
	int xv_in = 123456, xv_out = 0;
	xdrmem_create(&xdrs, xbuf, sizeof xbuf, XDR_ENCODE);
	assert(xdr_int(&xdrs, &xv_in) == TRUE);
	xdr_destroy(&xdrs);
	xdrmem_create(&xdrs, xbuf, sizeof xbuf, XDR_DECODE);
	assert(xdr_int(&xdrs, &xv_out) == TRUE && xv_out == 123456);
	xdr_destroy(&xdrs);

	assert(sigabbrev_np(SIGTERM) != NULL && strcmp(sigabbrev_np(SIGTERM), "TERM") == 0);
	assert(sigdescr_np(SIGTERM) != NULL);
	assert(rpmatch("yes") == 1 && rpmatch("no") == 0);
	mtrace(); muntrace();
	assert(mprobe(pbuf) == MCHECK_DISABLED);

	re_set_syntax(RE_SYNTAX_GREP);
	struct re_pattern_buffer rep;
	memset(&rep, 0, sizeof rep);
	assert(re_compile_pattern("\\(a\\|ab\\)", 9, &rep) == NULL);
	assert(re_search(&rep, "xxab", 4, 0, 4, NULL) == 2);
	regfree(&rep);

	struct addrinfo *ai = NULL;
	assert(getaddrinfo("127.0.0.1", NULL, NULL, &ai) == 0 && ai != NULL);
	freeaddrinfo(ai);

	char mvbuf[128];
	memset(mvbuf, 'Q', sizeof mvbuf);
	mvbuf[sizeof mvbuf - 1] = '\0';
	assert(strlen(mvbuf) == sizeof mvbuf - 1);
	memmove(mvbuf + 3, mvbuf, 96);
	assert(mvbuf[3] == 'Q' && mvbuf[98] == 'Q');

	posix_spawn_file_actions_t fa;
	assert(posix_spawn_file_actions_init(&fa) == 0);
	assert(posix_spawn_file_actions_addchdir(&fa, "/tmp") == 0);
	assert(posix_spawn_file_actions_addfchdir(&fa, 0) == 0);
	posix_spawn_file_actions_destroy(&fa);

	errno = 0;
	void *ms = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(ms != MAP_FAILED);
	int ms_rc = mseal(ms, 4096, 0);
	assert(ms_rc == 0 || errno == ENOSYS || errno == EPERM);
	if (ms_rc != 0) munmap(ms, 4096);

	struct timespec ts_c23, res_c23;
	assert(timespec_getres(NULL, TIME_MONOTONIC) == TIME_MONOTONIC);
	assert(timespec_getres(&res_c23, TIME_ACTIVE) == TIME_ACTIVE);
	assert(timespec_get(&ts_c23, TIME_THREAD_ACTIVE) == TIME_THREAD_ACTIVE);
	assert(timespec_get(&ts_c23, TIME_MONOTONIC) == TIME_MONOTONIC);

	assert(((struct { int a, b; }){1, 1}).b == 1);
	assert(umaxabs(INTMAX_MIN) == (uintmax_t)INTMAX_MAX + 1ULL);

	char secbuf[16];
	assert(memset_explicit(secbuf, 0x55, sizeof secbuf) == secbuf);
	assert(secbuf[0] == 0x55 && secbuf[15] == 0x55);
	assert(memalignment(NULL) == 0);
	assert(memalignment((void *)0x1008) == 8);

	feclearexcept(FE_ALL_EXCEPT);
	assert(fromfp(2.75, FP_INT_TOWARDZERO, 8) == 2.0);
	assert(ufromfp(3.25, FP_INT_TONEAREST, 8) == 3.0);
	assert(fromfpx(2.5, FP_INT_TOWARDZERO, 8) == 2.0 && fetestexcept(FE_INEXACT));
	feclearexcept(FE_ALL_EXCEPT);
	assert(ufromfpx(4.0, FP_INT_TONEAREST, 8) == 4.0 && !fetestexcept(FE_INEXACT));

	unsigned gc_cpu = ~0U, gc_node = ~0U;
	assert(getcpu(&gc_cpu, &gc_node) == 0 && gc_cpu != ~0U && gc_node != ~0U);
	assert(getcpu(NULL, NULL) == 0);

	dev_t dv = gnu_dev_makedev(259, 42);
	assert(gnu_dev_major(dv) == 259 && gnu_dev_minor(dv) == 42);
	size_t tls_sz = 0, tls_al = 0;
	_dl_get_tls_static_info(&tls_sz, &tls_al);
	assert(tls_sz > 0 && tls_al > 0);

	assert(strtoll_l("-42", NULL, 10, LC_GLOBAL_LOCALE) == -42LL);
	assert(strtoull_l("0x2a", NULL, 0, LC_GLOBAL_LOCALE) == 42ULL);
	void *lm = __libc_malloc(32);
	assert(lm != NULL);
	lm = __libc_realloc(lm, 64);
	assert(lm != NULL);
	__libc_free(lm);
	void *lc = __libc_calloc(4, 8);
	assert(lc != NULL && ((unsigned char *)lc)[3] == 0);
	__libc_free(lc);
	void *la = __libc_memalign(256, 64);
	assert(la != NULL && (((uintptr_t)la) & 255) == 0);
	__libc_free(la);

	assert(sched_getscheduler(0) >= 0);
	struct sched_param sp_chk = {0};
	assert(sched_getparam(0, &sp_chk) == 0);
	errno = 0;
	assert(process_mrelease(-1, 0) == -1 && (errno == EBADF || errno == ENOSYS));

	pthread_barrier_t tcb_bar;
	assert(pthread_barrier_init(&tcb_bar, NULL, 2) == 0);
	pthread_t tcb_thr;
	assert(pthread_create(&tcb_thr, NULL, thr_tcb_fn, &tcb_bar) == 0);
#ifdef __x86_64__
	void *main_self_10 = NULL;
	__asm__("mov %%fs:0x10,%0" : "=r"(main_self_10));
	assert(main_self_10 == (void *)pthread_self());
#endif
	pthread_barrier_wait(&tcb_bar);
	int pk_rc = 0;
	for (int pk_i = 0; pk_i < 200; pk_i++) {
		pk_rc = pthread_kill(tcb_thr, 0);
		if (pk_rc == ESRCH) break;
		struct timespec pk_ts = { 0, 5000000 };
		nanosleep(&pk_ts, NULL);
	}
	assert(pk_rc == ESRCH);
	assert(pthread_kill(tcb_thr, -1) == EINVAL);
	assert(pthread_cancel(tcb_thr) == 0);
	assert(pthread_join(tcb_thr, NULL) == 0);
	pthread_barrier_destroy(&tcb_bar);

	pthread_mutex_t rm = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
	assert(pthread_mutex_lock(&rm) == 0);
#ifdef __LP64__
	assert(((volatile int *)&rm)[2] == (int)syscall(SYS_gettid));
#endif
	assert(pthread_mutex_unlock(&rm) == 0);
#ifdef __LP64__
	assert(((volatile int *)&rm)[2] == 0);
#endif
	assert(pthread_mutex_destroy(&rm) == 0);

	/* Non-robust recursive mutexes must not link into robust_list */
	pthread_mutex_t rm_outer = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
	pthread_mutex_t *rm_inner = mmap(NULL, 4096, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
	assert(rm_inner != MAP_FAILED);
	pthread_mutexattr_t rm_attr;
	assert(pthread_mutexattr_init(&rm_attr) == 0);
	assert(pthread_mutexattr_settype(&rm_attr, PTHREAD_MUTEX_RECURSIVE) == 0);
	assert(pthread_mutex_init(rm_inner, &rm_attr) == 0);
	assert(pthread_mutexattr_destroy(&rm_attr) == 0);
	assert(pthread_mutex_lock(&rm_outer) == 0);
	assert(pthread_mutex_lock(rm_inner) == 0);
	assert(munmap(rm_inner, 4096) == 0);
	assert(pthread_mutex_unlock(&rm_outer) == 0);
	assert(pthread_mutex_destroy(&rm_outer) == 0);

	check_robust_list_init();
	pthread_mutexattr_t rma;
	pthread_mutex_t robm;
	assert(pthread_mutexattr_init(&rma) == 0);
	assert(pthread_mutexattr_setrobust(&rma, PTHREAD_MUTEX_ROBUST) == 0);
	assert(pthread_mutex_init(&robm, &rma) == 0);
	assert(pthread_mutex_lock(&robm) == 0);
	assert(pthread_mutex_unlock(&robm) == 0);
	assert(pthread_mutex_destroy(&robm) == 0);
	assert(pthread_mutexattr_destroy(&rma) == 0);
	pid_t rf_pid = fork();
	assert(rf_pid >= 0);
	if (rf_pid == 0) {
		check_robust_list_init();
		_exit(0);
	}
	int rf_st = 0;
	assert(waitpid(rf_pid, &rf_st, 0) == rf_pid && WIFEXITED(rf_st) && WEXITSTATUS(rf_st) == 0);

	void *cstack = aligned_alloc(16, 16384);
	void *ctls = aligned_alloc(64, 4096);
	assert(cstack != NULL && ctls != NULL);
	memset(ctls, 0, 4096);
	volatile int cflag = 0;
	int cpid = clone(clone_tls_fn, (char *)cstack + 16384,
		CLONE_VM | CLONE_VFORK | CLONE_SETTLS | SIGCHLD,
		(void *)&cflag, NULL, ctls, NULL);
	assert(cpid > 0);
	int wst = 0;
	assert(waitpid(cpid, &wst, 0) == cpid && WIFEXITED(wst) && WEXITSTATUS(wst) == 0);
	assert(cflag == 1);
	free(ctls);
	free(cstack);
	return 0;
}
EOF
	musl_cc -O2 -D_FORTIFY_SOURCE=2 "$TMPD/smoke.c" -o "$TMPD/smoke_dyn" -lpthread -ldl -lm
	run_dyn "$TMPD/smoke_dyn"
	musl_cc -O2 -D_FORTIFY_SOURCE=2 -DSTATIC_BUILD -static "$TMPD/smoke.c" -o "$TMPD/smoke_sta" -lpthread -lm
	"$TMPD/smoke_sta"

	# 5.2 ISO C23 Const-Preserving _Generic & Runtime Smoke
	C23_FLAG="-std=c2x"
	if musl_cc -std=c23 -x c /dev/null -fsyntax-only >/dev/null 2>&1; then
		C23_FLAG="-std=c23"
	fi
	cat > "$TMPD/smoke_c23.c" <<'EOF'
#define _ISOC2Y_SOURCE
#include <assert.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef __STDC_ISO_10646__
#error "__STDC_ISO_10646__ must be defined after <wchar.h>"
#endif

static int cmp_int(const void *a, const void *b) {
	return *(const int *)a - *(const int *)b;
}

int main(void) {
	const char *cs = "hello world";
	char msa[] = "hello world";
	char *ms = msa;
	const void *cv = cs;
	void *mv = ms;
	const wchar_t *cws = L"hello world";
	wchar_t mwsa[] = L"hello world";
	wchar_t *mws = mwsa;
	const int ci = 2;
	const int arr[] = {1, 2, 3};
	int marr[] = {1, 2, 3};

	_Static_assert(_Generic(memchr(cv, 'e', 5), const void *: 1, default: 0), "memchr const");
	_Static_assert(_Generic(memchr(mv, 'e', 5), void *: 1, default: 0), "memchr mut");
	_Static_assert(_Generic(strchr(cs, 'e'), const char *: 1, default: 0), "strchr const");
	_Static_assert(_Generic(strchr(ms, 'e'), char *: 1, default: 0), "strchr mut");
	_Static_assert(_Generic(strpbrk(cs, "eo"), const char *: 1, default: 0), "strpbrk const");
	_Static_assert(_Generic(strpbrk(ms, "eo"), char *: 1, default: 0), "strpbrk mut");
	_Static_assert(_Generic(strrchr(cs, 'o'), const char *: 1, default: 0), "strrchr const");
	_Static_assert(_Generic(strrchr(ms, 'o'), char *: 1, default: 0), "strrchr mut");
	_Static_assert(_Generic(strstr(cs, "wo"), const char *: 1, default: 0), "strstr const");
	_Static_assert(_Generic(strstr(ms, "wo"), char *: 1, default: 0), "strstr mut");
	_Static_assert(_Generic(bsearch(&ci, arr, 3, sizeof(int), cmp_int), const void *: 1, default: 0), "bsearch const");
	_Static_assert(_Generic(bsearch(&ci, marr, 3, sizeof(int), cmp_int), void *: 1, default: 0), "bsearch mut");
	_Static_assert(_Generic(wcschr(cws, L'e'), const wchar_t *: 1, default: 0), "wcschr const");
	_Static_assert(_Generic(wcschr(mws, L'e'), wchar_t *: 1, default: 0), "wcschr mut");
	_Static_assert(_Generic(wcspbrk(cws, L"eo"), const wchar_t *: 1, default: 0), "wcspbrk const");
	_Static_assert(_Generic(wcspbrk(mws, L"eo"), wchar_t *: 1, default: 0), "wcspbrk mut");
	_Static_assert(_Generic(wcsrchr(cws, L'o'), const wchar_t *: 1, default: 0), "wcsrchr const");
	_Static_assert(_Generic(wcsrchr(mws, L'o'), wchar_t *: 1, default: 0), "wcsrchr mut");
	_Static_assert(_Generic(wcsstr(cws, L"wo"), const wchar_t *: 1, default: 0), "wcsstr const");
	_Static_assert(_Generic(wcsstr(mws, L"wo"), wchar_t *: 1, default: 0), "wcsstr mut");
	_Static_assert(_Generic(wmemchr(cws, L'e', 5), const wchar_t *: 1, default: 0), "wmemchr const");
	_Static_assert(_Generic(wmemchr(mws, L'e', 5), wchar_t *: 1, default: 0), "wmemchr mut");

	assert((struct { int a, b; }){2, 3}.b == 3);
	assert(strstr(ms, "world") == ms + 6);
	assert(umaxabs(-7) == 7);
	return 0;
}
EOF
	musl_cc "$C23_FLAG" -O2 -D_FORTIFY_SOURCE=2 "$TMPD/smoke_c23.c" -o "$TMPD/smoke_c23"
	run_dyn "$TMPD/smoke_c23"

	# 5.3 Dynamic Linker RTLD_NEXT Ordering & Constructor (argc, argv, envp) Args
	cat > "$TMPD/ctor_arg.c" <<'EOF'
#include <stddef.h>
static int ctor_ok = 0;
__attribute__((constructor))
static void on_load(int argc, char **argv, char **envp) {
	if (argc > 0 && argv && argv[0] && argv[0][0] && envp)
		ctor_ok = 1;
}
int ctor_get_ok(void) { return ctor_ok; }
EOF
	musl_cc -O2 -shared -fPIC "$TMPD/ctor_arg.c" -o "$TMPD/libctorarg.so"

	cat > "$TMPD/interpose_close.c" <<'EOF'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stddef.h>
#include <unistd.h>
static int (*real_close_fn)(int) = NULL;
int close(int fd) {
	if (!real_close_fn)
		real_close_fn = (int (*)(int))dlsym(RTLD_NEXT, "close");
	return real_close_fn ? real_close_fn(fd) : -1;
}
void *next_close_ptr(void) {
	return dlsym(RTLD_NEXT, "close");
}
int self_close_distinct(void) {
	void *p = dlsym(RTLD_NEXT, "close");
	return p != NULL && p != (void *)&close;
}
EOF
	musl_cc -O2 -shared -fPIC "$TMPD/interpose_close.c" -o "$TMPD/libinterpose.so" -ldl

	cat > "$TMPD/dl_next_order.c" <<'EOF'
#include <assert.h>
#include <dlfcn.h>
#include <math.h>
#include <unistd.h>
extern int self_close_distinct(void);
extern void *next_close_ptr(void);
int main(void) {
	assert(fabs(-2.0) == 2.0);
	assert(self_close_distinct() == 1);
	assert(next_close_ptr() != NULL);
	return close(-1) == -1 ? 0 : 1;
}
EOF
	musl_cc -O2 "$TMPD/dl_next_order.c" -o "$TMPD/dl_next_order" -Wl,--no-as-needed -lm "$TMPD/libinterpose.so" -Wl,-rpath,"$TMPD"
	run_dyn "$TMPD/dl_next_order"

	# 5.4 Seccomp SIGSYS Delivery Under Internal Signal Blocking
	cat > "$TMPD/seccomp_sigsys.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

#if defined(__x86_64__) || defined(__aarch64__)
struct sc_filter { uint16_t code; uint8_t jt, jf; uint32_t k; };
struct sc_fprog { uint16_t len; struct sc_filter *filter; };

static volatile sig_atomic_t sigsys_traps = 0;
static volatile int sleeper_stop = 0;

static void on_sigsys(int sig, siginfo_t *info, void *uc) {
	(void)sig; (void)info;
	sigsys_traps++;
#if defined(__x86_64__)
	((ucontext_t *)uc)->uc_mcontext.gregs[REG_RAX] = -EPERM;
#elif defined(__aarch64__)
	((ucontext_t *)uc)->uc_mcontext.regs[0] = -EPERM;
#endif
}

static void *sleeper_fn(void *arg) {
	(void)arg;
	int pol = 0;
	struct sched_param sp = {0};
	/* Self call must pass pid=0 and bypass arg0!=0 seccomp traps */
	assert(pthread_getschedparam(pthread_self(), &pol, &sp) == 0);
	while (!sleeper_stop) usleep(1000);
	return NULL;
}

int main(void) {
	struct sigaction sa = {0};
	sa.sa_sigaction = on_sigsys;
	sa.sa_flags = SA_SIGINFO | SA_NODEFER;
	assert(sigaction(SIGSYS, &sa, NULL) == 0);

	/* Trap SYS_sched_getparam only when arg0 != 0 (no UAPI headers needed) */
	struct sc_filter filter[] = {
		{ 0x20, 0, 0, 0 },                     /* LD W ABS offsetof(seccomp_data, nr) */
		{ 0x15, 0, 3, SYS_sched_getparam },    /* JEQ SYS_sched_getparam */
		{ 0x20, 0, 0, 16 },                    /* LD W ABS offsetof(seccomp_data, args[0]) */
		{ 0x15, 1, 0, 0 },                     /* JEQ 0 -> ALLOW */
		{ 0x06, 0, 0, 0x00030000U },           /* RET SECCOMP_RET_TRAP */
		{ 0x06, 0, 0, 0x7fff0000U },           /* RET SECCOMP_RET_ALLOW */
	};
	struct sc_fprog prog = {
		.len = (uint16_t)(sizeof(filter) / sizeof(filter[0])),
		.filter = filter,
	};
	if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) return 0;
	if (prctl(PR_SET_SECCOMP, 2, &prog) != 0) return 0;

	pthread_t th;
	assert(pthread_create(&th, NULL, sleeper_fn, NULL) == 0);
	int pol = 0;
	struct sched_param sp = {0};
	/* Cross-thread call traps via SECCOMP_RET_TRAP; SIGSYS must not be blocked */
	int r = pthread_getschedparam(th, &pol, &sp);
	sleeper_stop = 1;
	assert(pthread_join(th, NULL) == 0);
	assert(r == EPERM);
	assert(sigsys_traps == 1);
	return 0;
}
#else
int main(void) { return 0; }
#endif
EOF
	musl_cc -O2 -Wall -Werror "$TMPD/seccomp_sigsys.c" -o "$TMPD/seccomp_sigsys"
	run_dyn "$TMPD/seccomp_sigsys"

	# RTLD_LOCAL dlopen + RTLD_NEXT resolution + multithreaded dynamic TLS
	cat > "$TMPD/dl_local_next.c" <<'EOF'
#include <assert.h>
#include <dlfcn.h>
#include <stddef.h>
int main(int argc, char **argv) {
	(void)argc;
	void *h1 = dlopen(argv[1], RTLD_NOW);
	assert(h1 != NULL);
	int (*ctor_ok)(void) = (int (*)(void))dlsym(h1, "ctor_get_ok");
	assert(ctor_ok != NULL && ctor_ok() == 1);
	dlclose(h1);

	void *h2 = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
	assert(h2 != NULL);
	void *(*next_ptr)(void) = (void *(*)(void))dlsym(h2, "next_close_ptr");
	int (*close_fn)(int) = (int (*)(int))dlsym(h2, "close");
	void *libc_close = dlsym(RTLD_DEFAULT, "close");
	assert(libc_close != NULL);
	assert(next_ptr != NULL && next_ptr() == libc_close && next_ptr() != (void *)close_fn);
	assert(close_fn != NULL && close_fn(-1) == -1);
	dlclose(h2);
	return 0;
}
EOF
	musl_cc -O2 "$TMPD/dl_local_next.c" -o "$TMPD/dl_local_next" -ldl
	run_dyn "$TMPD/dl_local_next" "$TMPD/libctorarg.so" "$TMPD/libinterpose.so"

	cat > "$TMPD/tls_mod.c" <<'EOF'
__thread int tls_mod_val = 4242;
int get_tls_mod_val(void) { return tls_mod_val; }
EOF
	musl_cc -O2 -shared -fPIC "$TMPD/tls_mod.c" -o "$TMPD/libtlsmod.so"

	cat > "$TMPD/mt_dl_tls.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/resource.h>
#include <unistd.h>
struct mt_arg {
	pthread_barrier_t *bar;
	size_t wstack;
};
static void *idle_worker(void *arg) {
	struct mt_arg *ma = (struct mt_arg *)arg;
	pthread_attr_t wattr;
	void *waddr = NULL;
	size_t wsz = 0;
	assert(pthread_getattr_np(pthread_self(), &wattr) == 0);
	assert(pthread_attr_getstack(&wattr, &waddr, &wsz) == 0);
	pthread_attr_destroy(&wattr);
	ma->wstack = wsz;
	pthread_barrier_wait(ma->bar);
	pthread_barrier_wait(ma->bar);
	return NULL;
}
int main(int argc, char **argv) {
	(void)argc;
	assert(pthread_kill(pthread_self(), 0) == 0);
	assert(raise(0) == 0);

	pthread_attr_t mattr;
	void *maddr = NULL;
	size_t msz = 0;
	int local_var = 0;
	errno = EPERM;
	assert(pthread_getattr_np(pthread_self(), &mattr) == 0);
	assert(errno == EPERM);
	assert(pthread_attr_getstack(&mattr, &maddr, &msz) == 0);
	pthread_attr_destroy(&mattr);
	assert((uintptr_t)&local_var >= (uintptr_t)maddr);
	assert((uintptr_t)&local_var < (uintptr_t)maddr + msz);
	struct rlimit rl;
	if (getrlimit(RLIMIT_STACK, &rl) == 0 && (rl.rlim_cur == RLIM_INFINITY || rl.rlim_cur >= (2UL << 20)))
		assert(msz >= (1UL << 20));

	pthread_barrier_t bar;
	assert(pthread_barrier_init(&bar, NULL, 2) == 0);
	struct mt_arg ma = { &bar, 0 };
	pthread_t th;
	assert(pthread_create(&th, NULL, idle_worker, &ma) == 0);
	pthread_barrier_wait(&bar);
	assert(ma.wstack >= (2UL << 20));
	void *h = dlopen(argv[1], RTLD_NOW);
	assert(h != NULL);
	int (*fn)(void) = (int (*)(void))dlsym(h, "get_tls_mod_val");
	assert(fn != NULL && fn() == 4242);
	pthread_barrier_wait(&bar);
	assert(pthread_join(th, NULL) == 0);
	pthread_barrier_destroy(&bar);
	dlclose(h);
	return 0;
}
EOF
	musl_cc -O2 "$TMPD/mt_dl_tls.c" -o "$TMPD/mt_dl_tls" -lpthread -ldl
	run_dyn "$TMPD/mt_dl_tls" "$TMPD/libtlsmod.so"

	# 5.5 Extended Linux/Systemd API & R_X86_64_COPY Preload Smoke
	cat > "$TMPD/posix_err.c" <<'EOF'
#define _POSIX_C_SOURCE 200809L
#include <libgen.h>
#include <string.h>
int check_posix_strerror_r(int errnum, char *buf, size_t len) {
	return strerror_r(errnum, buf, len);
}
char *check_posix_basename(char *s) {
	return basename(s);
}
EOF
	musl_cc -O2 -c "$TMPD/posix_err.c" -o "$TMPD/posix_err.o"

	cat > "$TMPD/systemd_compat.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#define size sizeof(int)
#include <dlfcn.h>
#undef size
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
_Static_assert(FTW_F == 0 && FTW_D == 1 && FTW_DNR == 2 && FTW_NS == 3 &&
               FTW_SL == 4 && FTW_DP == 5 && FTW_SLN == 6,
               "FTW_* typeflag ABI mismatch");
#include <glob.h>
#include <gshadow.h>
#include <link.h>
#include <locale.h>
#include <mntent.h>
#include <netdb.h>
#include <obstack.h>
#include <printf.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timex.h>
#include <sys/wait.h>
_Static_assert(W_EXITCODE(42, 0) == (42 << 8) && W_EXITCODE(0, 9) == 9 &&
               W_STOPCODE(19) == ((19 << 8) | 0x7f) && WCOREFLAG == 0x80,
               "sys/wait.h W_EXITCODE/W_STOPCODE/WCOREFLAG mismatch");
#include <unistd.h>
#include <utmp.h>
#include <utmpx.h>

extern int check_posix_strerror_r(int errnum, char *buf, size_t len);
extern char *check_posix_basename(char *s);
struct stdout_member_test { int (*stdout)(void); };
static int retry_once(int *n) { if ((*n)++ == 0) { errno = EINTR; return -1; } return 7; }
extern int __obstack_printf_chk(struct obstack *restrict h, int flag, const char *restrict fmt, ...);
extern struct cmsghdr *__cmsg_nxthdr(struct msghdr *mhdr, struct cmsghdr *cmsg);
#define obstack_chunk_alloc malloc
#define obstack_chunk_free free

struct phdr_seen {
	unsigned long phdr;
	unsigned long phnum;
};
static int capture_main_phdr(struct dl_phdr_info *info, size_t size, void *data) {
	(void)size;
	struct phdr_seen *out = (struct phdr_seen *)data;
	out->phdr = (unsigned long)info->dlpi_phdr;
	out->phnum = (unsigned long)info->dlpi_phnum;
	return 1;
}

static char nftw_log[256];
static int nftw_cb(const char *fpath, const struct stat *sb, int typeflag, struct FTW *ftwbuf) {
	(void)sb;
	(void)typeflag;
	const char *base = fpath + ftwbuf->base;
	if (strlen(nftw_log) + strlen(base) + 2 < sizeof(nftw_log)) {
		if (nftw_log[0]) strcat(nftw_log, ",");
		strcat(nftw_log, base);
	}
	if (strcmp(base, "skip_sub") == 0)
		return FTW_SKIP_SUBTREE;
	if (strcmp(base, "skip_sib_trigger") == 0)
		return FTW_SKIP_SIBLINGS;
	if (strcmp(base, "stop_here") == 0)
		return FTW_STOP;
	return FTW_CONTINUE;
}

int main(int argc, char **argv) {
	assert(argc >= 2);
	const char *work = argv[1];

	assert(STATX_DIO_READ_ALIGN == 0x20000U);
	assert(sizeof(struct statx) == 256);
	assert(PR_SET_MDWE == 65);
	assert(PR_THP_DISABLE_EXCEPT_ADVISED == (1 << 1));
	assert(PR_SET_MEMORY_MERGE == 67);
	assert(NETDB_INTERNAL == -1 && NETDB_SUCCESS == 0);
	assert(UTMPX_FILE[0] == '/' && ACCOUNTING == 9);
	assert(ILL_BADIADDR == 9 && SEGV_ADIPERR == 7 && FPE_CONDTRAP == 15);

	char ebuf[128];
	char *gp = strerror_r(ENOENT, ebuf, sizeof(ebuf));
	assert(gp != NULL && gp[0] != '\0');
	char pbuf[128];
	assert(check_posix_strerror_r(ENOENT, pbuf, sizeof(pbuf)) == 0);
	assert(strcmp(gp, pbuf) == 0);

	int dfd = open(".", O_RDONLY | O_DIRECTORY);
	assert(dfd >= 0);
	char dbuf[4096];
	ssize_t n = getdents64(dfd, dbuf, sizeof(dbuf));
	assert(n > 0);
	close(dfd);

	char gs_path[256];
	snprintf(gs_path, sizeof(gs_path), "%s/gshadow", work);
	FILE *fp = fopen(gs_path, "w+");
	assert(fp != NULL);
	char *adms[] = { "root", NULL };
	char *mems[] = { "alice", "bob", NULL };
	struct sgrp out = { "wheel", "!", adms, mems };
	assert(putsgent(&out, fp) == 0);
	rewind(fp);
	char small[8];
	struct sgrp sg, *res = NULL;
	assert(fgetsgent_r(fp, &sg, small, sizeof(small), &res) == ERANGE);
	assert(res == NULL);
	char big[512];
	assert(fgetsgent_r(fp, &sg, big, sizeof(big), &res) == 0 && res == &sg);
	assert(strcmp(sg.sg_namp, "wheel") == 0);
	assert(strcmp(sg.sg_passwd, "!") == 0);
	assert(sg.sg_adm[0] && strcmp(sg.sg_adm[0], "root") == 0 && sg.sg_adm[1] == NULL);
	assert(sg.sg_mem[0] && strcmp(sg.sg_mem[0], "alice") == 0 && strcmp(sg.sg_mem[1], "bob") == 0 && sg.sg_mem[2] == NULL);
	fclose(fp);

	assert(sgetsgent_r("adm:*::charlie", &sg, big, sizeof(big), &res) == 0 && res == &sg);
	assert(sg.sg_adm[0] == NULL && sg.sg_mem[0] && strcmp(sg.sg_mem[0], "charlie") == 0);

	char tree[256];
	snprintf(tree, sizeof(tree), "%s/tree", work);
	char sub1[256], sub2[256], f1[256], f2[256];
	snprintf(sub1, sizeof(sub1), "%s/skip_sub", tree);
	snprintf(sub2, sizeof(sub2), "%s/dir_sib", tree);
	mkdir(tree, 0755);
	mkdir(sub1, 0755);
	mkdir(sub2, 0755);
	snprintf(f1, sizeof(f1), "%s/hidden", sub1);
	close(open(f1, O_CREAT | O_WRONLY, 0644));
	snprintf(f1, sizeof(f1), "%s/a_one", tree);
	close(open(f1, O_CREAT | O_WRONLY, 0644));
	snprintf(f2, sizeof(f2), "%s/b_two", sub2);
	close(open(f2, O_CREAT | O_WRONLY, 0644));

	nftw_log[0] = 0;
	assert(nftw(tree, nftw_cb, 16, FTW_ACTIONRETVAL | FTW_PHYS) == 0);
	assert(strstr(nftw_log, "skip_sub") != NULL);
	assert(strstr(nftw_log, "hidden") == NULL);
	assert(strstr(nftw_log, "b_two") != NULL);

	char gpat[300];
	glob_t gl;
	snprintf(gpat, sizeof(gpat), "%s/{a_one,dir_sib,missing}", tree);
	assert(glob(gpat, GLOB_BRACE, NULL, &gl) == 0);
	assert(gl.gl_pathc == 2);
	globfree(&gl);

	snprintf(gpat, sizeof(gpat), "%s/*", tree);
	assert(glob(gpat, GLOB_ONLYDIR, NULL, &gl) == 0);
	assert(gl.gl_pathc == 2);
	globfree(&gl);

	snprintf(gpat, sizeof(gpat), "%s/no_such_literal", tree);
	assert(glob(gpat, GLOB_NOMAGIC, NULL, &gl) == 0);
	assert(gl.gl_pathc == 1 && strcmp(gl.gl_pathv[0], gpat) == 0);
	globfree(&gl);

	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		int efd = open("/bin/true", O_RDONLY | O_CLOEXEC);
		if (efd < 0) efd = open("/usr/bin/true", O_RDONLY | O_CLOEXEC);
		char *av[] = { "true", NULL };
		char *ev[] = { NULL };
		if (efd >= 0) execveat(efd, "", av, ev, AT_EMPTY_PATH);
		_exit(127);
	}
	int st = 0;
	assert(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);

	FILE *rf = fopen("/dev/null", "r");
	assert(rf != NULL);
	errno = 0;
	assert(putc('a', rf) == EOF && errno == EBADF);
	fclose(rf);

	int pt = 0;
	assert(parse_printf_format("%Zn", 1, &pt) == 1 && pt == (PA_INT | PA_FLAG_PTR));

	errno = 0;
	char *endp = NULL;
	assert(strtoll(".22s", &endp, 10) == 0 && endp && *endp == '.' && errno == 0);

	assert(strstr(strerror(200), "200") != NULL);
	assert(strstr(strerror_r(200, ebuf, sizeof(ebuf)), "200") != NULL);
	assert(strstr(strerror_r(-200, ebuf, sizeof(ebuf)), "-200") != NULL);

	struct phdr_seen ps = {0, 0};
	assert(dl_iterate_phdr(capture_main_phdr, &ps) == 1 && ps.phdr != 0 && ps.phnum > 0);
	assert(getauxval(AT_PHDR) == ps.phdr && getauxval(AT_PHNUM) == ps.phnum);

	struct obstack obs;
	obstack_init(&obs);
	assert(__obstack_printf_chk(&obs, 1, "chk:%d", 99) == 6);
	obstack_1grow(&obs, '\0');
	assert(strcmp((const char *)obstack_finish(&obs), "chk:99") == 0);
	obstack_free(&obs, NULL);

	char cbuf[CMSG_SPACE(sizeof(int)) * 2];
	struct msghdr mh = { .msg_control = cbuf, .msg_controllen = sizeof(cbuf) };
	struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
	cm->cmsg_len = CMSG_LEN(sizeof(int));
	assert(__cmsg_nxthdr(&mh, cm) != NULL);

	assert(glob_pattern_p("foo/*.txt", 1) == 1);
	assert(glob_pattern_p("foo/\\*.txt", 1) == 0);
	assert(glob_pattern_p("literal", 0) == 0);

	struct ntptimeval ntv = {0};
	assert(ntp_gettimex(&ntv) >= 0);
	struct utmp ut = {0};
	login(&ut);
	assert(logout("tty1") == 0);
	logwtmp("tty1", "user", "host");

	assert(innetgr("__nonexistent_netgroup__", NULL, NULL, NULL) == 0);
	assert(ruserok_af("localhost", 0, "u", "u", AF_INET) == -1);
	struct rpcent *rpc = getrpcbyname("portmapper");
	(void)rpc;
	endrpcent();

	assert(strcmp(_PATH_MOUNTED, MOUNTED) == 0);
	assert(strcmp(_PATH_MNTTAB, MNTTAB) == 0);
	int rc_try = 0;
	assert(TEMP_FAILURE_RETRY(retry_once(&rc_try)) == 7 && rc_try == 2);

	const char *gbase = "/a/b/";
	assert(strcmp(basename(gbase), "") == 0);
	char pbase[] = "/a/b/";
	assert(strcmp(check_posix_basename(pbase), "b") == 0);

	const unsigned short *ct = *__ctype_b_loc();
	assert((ct[(unsigned char)'A'] & _ISupper) != 0 && (ct[(unsigned char)'a'] & _ISlower) != 0);
	assert((ct[(unsigned char)'0'] & _ISdigit) != 0 && (ct[(unsigned char)' '] & _ISblank) != 0);
	assert((ct[(unsigned char)'!'] & _ISpunct) != 0 && (ct[(unsigned char)'A'] & _ISalnum) != 0);
	__locale_t gloc = newlocale(LC_CTYPE_MASK, "C", (locale_t)0);
	assert(gloc != (__locale_t)0);
	freelocale(gloc);

	return 0;
}
EOF
	musl_cc -O2 "$TMPD/systemd_compat.c" "$TMPD/posix_err.o" -o "$TMPD/systemd_compat"
	mkdir -p "$TMPD/sc_work"
	run_dyn "$TMPD/systemd_compat" "$TMPD/sc_work"

	cat > "$TMPD/preload_noop.c" <<'EOF'
int preload_noop_marker(void) { return 77; }
EOF
	musl_cc -O2 -shared -fPIC "$TMPD/preload_noop.c" -o "$TMPD/libpreload_noop.so"

	cat > "$TMPD/relcopy_stdout.c" <<'EOF'
#include <assert.h>
#include <stdio.h>
int main(void) {
	assert(stdout != NULL);
	fputs("REL_COPY_PRELOAD_OK\n", stdout);
	fflush(stdout);
	return 0;
}
EOF
	musl_cc -no-pie -O2 "$TMPD/relcopy_stdout.c" -o "$TMPD/relcopy_stdout"
	expect_line "REL_COPY_PRELOAD_OK" env LD_PRELOAD="$TMPD/libpreload_noop.so" "$LIBC" "$TMPD/relcopy_stdout"

	# 5.6 Kernel UAPI Bidirectional Inclusion-Order Hygiene
	if [ -d /usr/include/linux ] && [ -d /usr/include/asm ]; then
		mkdir -p "$TMPD/uapi_inc"
		ln -s /usr/include/linux "$TMPD/uapi_inc/linux"
		ln -s /usr/include/asm "$TMPD/uapi_inc/asm"
		ln -s /usr/include/asm-generic "$TMPD/uapi_inc/asm-generic"
		cat > "$TMPD/uapi_order1.c" <<'EOF'
#define _GNU_SOURCE
#include <netinet/in.h>
#include <netinet/if_ether.h>
#include <net/if.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <linux/in.h>
#include <linux/in6.h>
#include <linux/if_ether.h>
#include <linux/if.h>
#include <linux/stat.h>
#include <linux/xattr.h>
int main(void) { struct statx stx = {0}; return (int)stx.stx_mask; }
EOF
		cat > "$TMPD/uapi_order2.c" <<'EOF'
#define _GNU_SOURCE
#include <linux/in.h>
#include <linux/in6.h>
#include <linux/if_ether.h>
#include <linux/if.h>
#include <linux/if_arp.h>
#include <linux/pidfd.h>
#include <linux/stat.h>
#include <linux/xattr.h>
#include <netinet/in.h>
#include <netinet/if_ether.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <sys/pidfd.h>
#include <sys/stat.h>
#include <sys/xattr.h>
int main(void) {
	struct in6_addr a = {0};
	struct statx stx = {0};
	return a.s6_addr[0] + (int)stx.stx_mask;
}
EOF
		musl_cc -std=c11 -Wall -Werror -Qunused-arguments -isystem "$TMPD/uapi_inc" -c "$TMPD/uapi_order1.c" -o "$TMPD/uapi_order1.o"
		musl_cc -std=c11 -Wall -Werror -Qunused-arguments -isystem "$TMPD/uapi_inc" -c "$TMPD/uapi_order2.c" -o "$TMPD/uapi_order2.o"
	fi

	# 5.7 Coexistence Wrapper (lovelibc-clang / lovelibc-run) & Static-PIE Checks
	if [ -x "$PREFIX/bin/lovelibc-clang" ] && [ -x "$PREFIX/bin/lovelibc-run" ]; then
		cat > "$TMPD/coexist_app.c" <<'EOF'
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
int main(void) {
	void *h1 = dlopen("ld-lovelibc-x86_64.so.1", RTLD_NOW);
	void *h2 = dlopen("liblovelibc.so", RTLD_NOW);
	void *hc = dlopen("libc.so.6", RTLD_NOW);
	assert(h1 != NULL && h2 != NULL && hc != NULL);
	assert(dlsym(h1, "strlen") == dlsym(hc, "strlen"));
	assert(dlsym(h2, "strlen") == dlsym(hc, "strlen"));
	dlclose(h1);
	dlclose(h2);
	dlclose(hc);
	puts("COEXIST_WRAPPER_OK");
	return 0;
}
EOF
		lovelibc_cc -O2 -Wall -Werror "$TMPD/coexist_app.c" -o "$TMPD/coexist_app" -ldl
		if [ -n "$READELF_TOOL" ]; then
			"$READELF_TOOL" -l "$TMPD/coexist_app" | grep -q "ld-lovelibc-x86_64\.so\.1" || \
				die "lovelibc-clang binary missing ld-lovelibc PT_INTERP"
		fi
		expect_line "COEXIST_WRAPPER_OK" "$PREFIX/bin/lovelibc-run" "$TMPD/coexist_app"

		cat > "$TMPD/nolibc_static_pie.c" <<'EOF'
#include <sys/syscall.h>
void _start(void) {
#if defined(__x86_64__)
	__asm__ volatile("syscall" :: "a"(SYS_exit_group), "D"(0) : "rcx", "r11", "memory");
#elif defined(__i386__)
	__asm__ volatile("int $0x80" :: "a"(SYS_exit_group), "b"(0) : "memory");
#elif defined(__aarch64__)
	register long x8 __asm__("x8") = SYS_exit_group;
	register long x0 __asm__("x0") = 0;
	__asm__ volatile("svc #0" :: "r"(x8), "r"(x0) : "memory");
#endif
	for (;;) {}
}
EOF
		lovelibc_cc -nostartfiles -nodefaultlibs -static-pie "$TMPD/nolibc_static_pie.c" -o "$TMPD/nolibc_static_pie"
		if [ -n "$READELF_TOOL" ]; then
			! "$READELF_TOOL" -l "$TMPD/nolibc_static_pie" | grep -q "INTERP"
			! "$READELF_TOOL" -d "$TMPD/nolibc_static_pie" | grep -q "NEEDED"
		fi
		"$TMPD/nolibc_static_pie"

		mkdir -p "$TMPD/bundled_dir"
		cat > "$TMPD/bundled_dl.c" <<'EOF'
int bundled_dl_marker(void) { return 771; }
EOF
		cat > "$TMPD/bundled_pt.c" <<'EOF'
int bundled_pt_marker(void) { return 882; }
EOF
		lovelibc_cc -O2 -shared -fPIC -Wl,-soname,libdl.so "$TMPD/bundled_dl.c" -o "$TMPD/bundled_dir/libdl.so"
		lovelibc_cc -O2 -shared -fPIC -Wl,-soname,libpthread.so "$TMPD/bundled_pt.c" -o "$TMPD/bundled_dir/libpthread.so"
		cat > "$TMPD/bundled_app.c" <<'EOF'
#include <assert.h>
#include <dlfcn.h>
#include <stdatomic.h>
#include <stdio.h>
extern int bundled_dl_marker(void);
extern int bundled_pt_marker(void);
int main(void) {
	atomic_int v = 1;
	assert(atomic_fetch_add(&v, 2) == 1 && atomic_load(&v) == 3);
	assert(bundled_dl_marker() == 771);
	assert(bundled_pt_marker() == 882);
	void *hc = dlopen("libc.so", RTLD_NOW);
	assert(hc != NULL && dlsym(hc, "strlen") != NULL);
	dlclose(hc);
	puts("BUNDLED_CORE_RPATH_OK");
	return 0;
}
EOF
		lovelibc_cc -std=c11 -O2 -Wall -Werror -I/usr/include -I /usr/include \
			"$TMPD/bundled_app.c" \
			-L"$TMPD/bundled_dir" -L/usr/lib \
			-Wl,--disable-new-dtags,-rpath,'$ORIGIN/bundled_dir' \
			-ldl -lpthread -lc -o "$TMPD/bundled_app"
		if [ -n "$READELF_TOOL" ]; then
			"$READELF_TOOL" -d "$TMPD/bundled_app" | grep -q "\[libdl\.so\]"
			"$READELF_TOOL" -d "$TMPD/bundled_app" | grep -q "\[libpthread\.so\]"
			"$READELF_TOOL" -d "$TMPD/bundled_app" | grep -q "\[libc\.so\]"
			! "$READELF_TOOL" -d "$TMPD/bundled_app" | grep -q "libc\.so\.6"
		fi
		expect_line "BUNDLED_CORE_RPATH_OK" "$PREFIX/bin/lovelibc-run" "$TMPD/bundled_app"

		lovelibc_cc -nostdlib -static -Wl,-no-pie,-Ttext-segment=0x700000,-e,_start "$TMPD/nolibc_static_pie.c" -o "$TMPD/ttext_static"
		if [ -n "$READELF_TOOL" ]; then
			"$READELF_TOOL" -l "$TMPD/ttext_static" | grep -qE "0x0+700000"
		fi
		"$TMPD/ttext_static"

		lovelibc_cc -O2 -Wall -Werror "$TMPD/coexist_app.c" -lgcc_s -o "$TMPD/coexist_gcc_s"
		"$PREFIX/bin/lovelibc-run" "$TMPD/coexist_gcc_s" >/dev/null
	fi

	# 5.8 DSO SONAME Aliasing, Signal Restorer, & dlclose(__cxa_finalize) Order
	mkdir -p "$TMPD/soname_sub" "$TMPD/soname_user"
	cat > "$TMPD/soname_dep.c" <<'EOF'
int soname_dep_val(void) { return 314; }
EOF
	musl_cc -O2 -shared -fPIC -Wl,-soname,libsoname_dep_test.so "$TMPD/soname_dep.c" -o "$TMPD/soname_sub/libdep.so"
	cat > "$TMPD/soname_user.c" <<'EOF'
extern int soname_dep_val(void);
int soname_user_val(void) { return soname_dep_val() + 1; }
EOF
	musl_cc -O2 -shared -fPIC "$TMPD/soname_user.c" -L"$TMPD/soname_sub" -l:libdep.so -o "$TMPD/soname_user/libuser.so"
	cat > "$TMPD/dl_soname_sig.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <dlfcn.h>
#include <link.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

static void sig_usr1_cb(int s) { (void)s; }

struct restorer_match {
	uintptr_t addr;
	int found;
};

static int find_restorer_phdr(struct dl_phdr_info *info, size_t size, void *data) {
	(void)size;
	struct restorer_match *m = (struct restorer_match *)data;
	for (ElfW(Half) i = 0; i < info->dlpi_phnum; i++) {
		if (info->dlpi_phdr[i].p_type != PT_LOAD) continue;
		uintptr_t start = (uintptr_t)info->dlpi_addr + info->dlpi_phdr[i].p_vaddr;
		uintptr_t end = start + info->dlpi_phdr[i].p_memsz;
		if (m->addr >= start && m->addr < end) {
			m->found = 1;
			return 1;
		}
	}
	return 0;
}

int main(int argc, char **argv) {
	assert(argc >= 3);
	void *hdep = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
	assert(hdep != NULL);
	void *huser = dlopen(argv[2], RTLD_NOW);
	assert(huser != NULL);
	int (*fn)(void) = (int (*)(void))dlsym(huser, "soname_user_val");
	assert(fn != NULL && fn() == 315);
	dlclose(huser);
	dlclose(hdep);

	struct sigaction sa = {0}, old = {0};
	sa.sa_handler = sig_usr1_cb;
	sigemptyset(&sa.sa_mask);
	assert(sigaction(SIGUSR1, &sa, NULL) == 0);
	assert(sigaction(SIGUSR1, NULL, &old) == 0);
	assert(old.sa_handler == sig_usr1_cb);
#ifdef SA_RESTORER
	assert(old.sa_restorer != NULL);
	Dl_info dli;
	assert(dladdr((void *)(uintptr_t)old.sa_restorer, &dli) != 0);
	assert(dli.dli_fbase != NULL && dli.dli_fname != NULL);
	const char *dli_base = strrchr(dli.dli_fname, '/');
	dli_base = dli_base ? dli_base + 1 : dli.dli_fname;
	assert(strncmp(dli_base, "libc.so", 7) == 0 && (dli_base[7] == '\0' || dli_base[7] == '.'));
	struct restorer_match rm = { (uintptr_t)old.sa_restorer, 0 };
	assert(dl_iterate_phdr(find_restorer_phdr, &rm) == 1 && rm.found == 1);
#endif
#ifdef __x86_64__
	{
		unsigned long orig_fs = 0;
		uintptr_t dummy_tcb[16] = {0};
		dummy_tcb[5] = 0x123456789abcdef0ULL;
		long gr = syscall(SYS_arch_prctl, 0x1003, &orig_fs);
		assert(gr == 0 && orig_fs != 0);
		long sr1 = syscall(SYS_arch_prctl, 0x1002, (unsigned long)dummy_tcb);
		long sr2 = syscall(SYS_arch_prctl, 0x1002, orig_fs);
		assert(sr1 == 0 && sr2 == 0);
	}
#endif
	puts("DL_SONAME_SIG_RESTORER_OK");
	return 0;
}
EOF
	musl_cc -O2 -Wall -Werror "$TMPD/dl_soname_sig.c" -o "$TMPD/dl_soname_sig" -ldl
	expect_line "DL_SONAME_SIG_RESTORER_OK" run_dyn "$TMPD/dl_soname_sig" "$TMPD/soname_sub/libdep.so" "$TMPD/soname_user/libuser.so"

	cat > "$TMPD/atexit_dso.c" <<'EOF'
#include <stdlib.h>
static int *dso_cleanup_flag = NULL;
static void dso_cleanup(void) {
	if (dso_cleanup_flag) *dso_cleanup_flag += 1;
}
void register_dso_atexit(int *flag) {
	dso_cleanup_flag = flag;
	atexit(dso_cleanup);
}
EOF
	musl_cc -O2 -shared -fPIC "$TMPD/atexit_dso.c" -o "$TMPD/libatexit_dso.so"
	cat > "$TMPD/atexit_main.c" <<'EOF'
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
int main(int argc, char **argv) {
	assert(argc >= 2);
	int cleaned = 0;
	void *h = dlopen(argv[1], RTLD_NOW);
	assert(h != NULL);
	void (*reg)(int *) = (void (*)(int *))dlsym(h, "register_dso_atexit");
	assert(reg != NULL);
	reg(&cleaned);
	assert(cleaned == 0);
	assert(dlclose(h) == 0);
	assert(cleaned == 1);
	puts("ATEXIT_DLCLOSE_OK");
	return 0;
}
EOF
	musl_cc -O2 -Wall -Werror "$TMPD/atexit_main.c" -o "$TMPD/atexit_main" -ldl
	expect_line "ATEXIT_DLCLOSE_OK" run_dyn "$TMPD/atexit_main" "$TMPD/libatexit_dso.so"

	cat > "$TMPD/cdefs_onexit_test.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/cdefs.h>

__BEGIN_DECLS
__attribute_const__ static int add_one(int x) { return x + 1; }
__END_DECLS

static void on_exit_cb(int status, void *arg) {
	printf("ON_EXIT:%s:%d\n", (const char *)arg, status);
}
static void atexit_cb(void) {
	puts("ATEXIT_CB");
}

int main(void) {
	assert(add_one(4) == 5);
	__pthread_unwind_buf_t ubuf;
	int r = __sigsetjmp((struct __jmp_buf_tag *)(void *)ubuf.__cancel_jmp_buf, 0);
	assert(r == 0);
	assert(on_exit(on_exit_cb, "first") == 0);
	assert(atexit(atexit_cb) == 0);
	assert(on_exit(on_exit_cb, "second") == 0);
	puts("CDEFS_SIGSETJMP_OK");
	exit(42);
}
EOF
	musl_cc -std=c11 -O2 -Wall -Werror "$TMPD/cdefs_onexit_test.c" -o "$TMPD/cdefs_onexit_test"
	rc=0
	run_dyn "$TMPD/cdefs_onexit_test" > "$TMPD/cdefs_onexit.out" || rc=$?
	test "$rc" = 42
	printf "CDEFS_SIGSETJMP_OK\nON_EXIT:second:42\nATEXIT_CB\nON_EXIT:first:42\n" > "$TMPD/cdefs_onexit.exp"
	cmp "$TMPD/cdefs_onexit.out" "$TMPD/cdefs_onexit.exp"

	# 5.9 Regression Suite (ptrace/sysconf cache, M6 compat, multiarch skip, review regressions)
	cat > "$TMPD/sys_ptrace_cache_test.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <sys/ptrace.h>
#include <sys/types.h>
#include <sys/user.h>
#include <unistd.h>

static void take_ptrace_op(enum __ptrace_request op) {
	(void)op;
}

int main(void) {
	loff_t off = 123;
	assert(off == 123);
	take_ptrace_op(PTRACE_GETSIGINFO);
	take_ptrace_op(PTRACE_SYSEMU);
	struct sigevent sev = {0};
	sev.sigev_notify = SIGEV_THREAD_ID;
	sev._sigev_un._tid = getpid();
	assert(sev.sigev_notify_thread_id == getpid());
	struct user_regs_struct regs = {0};
	unsigned long long *rip_p = &regs.rip;
	*rip_p = 0x1234ULL;
	assert(regs.rip == 0x1234ULL);
	long dline = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
	assert(dline >= 0);
	puts("SYS_PTRACE_CACHE_OK");
	return 0;
}
EOF
	musl_cc -std=c11 -O2 -Wall -Werror "$TMPD/sys_ptrace_cache_test.c" -o "$TMPD/sys_ptrace_cache_test"
	expect_line "SYS_PTRACE_CACHE_OK" run_dyn "$TMPD/sys_ptrace_cache_test"

	cat > "$TMPD/m6_compat_reg_test.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <glob.h>
#include <netdb.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <utmpx.h>

_Static_assert(_POSIX_C_SOURCE >= 200809L, "_GNU_SOURCE must imply _POSIX_C_SOURCE >= 200809L");
#if defined(__x86_64__) && !defined(__ILP32__)
_Static_assert(sizeof(struct utmpx) == 384, "x86_64 LP64 struct utmpx size");
#endif

static volatile int clone_tid_clears = 1;
static volatile int clone_ran = 0;

static int clone_worker(void *arg) {
	*(volatile int *)arg = 1;
	syscall(SYS_exit, 0);
	return 0;
}

int main(int argc, char **argv) {
	assert(argc >= 2);
	const char *dir = argv[1];

	/* glob() must allocate each gl_pathv[i] independently so elements can be freed */
	char pat[512], f1[512], f2[512];
	snprintf(f1, sizeof f1, "%s/g_alpha", dir);
	snprintf(f2, sizeof f2, "%s/g_beta", dir);
	int fd1 = open(f1, O_CREAT | O_RDWR, 0644);
	int fd2 = open(f2, O_CREAT | O_RDWR, 0644);
	assert(fd1 >= 0 && fd2 >= 0);
	close(fd1);
	close(fd2);
	snprintf(pat, sizeof pat, "%s/g_*", dir);
	glob_t g;
	assert(glob(pat, 0, NULL, &g) == 0);
	assert(g.gl_pathc == 2);
	for (size_t i = 0; i < g.gl_pathc; i++) {
		free(g.gl_pathv[i]);
		g.gl_pathv[i] = NULL;
	}
	free(g.gl_pathv);

	/* utmpx file-backed operations */
	char utpath[512], wtpath[512];
	snprintf(utpath, sizeof utpath, "%s/utmp", dir);
	snprintf(wtpath, sizeof wtpath, "%s/wtmp", dir);
	unlink(utpath);
	unlink(wtpath);
	assert(utmpxname(utpath) == 0);
	struct utmpx uin = {0};
	uin.ut_type = USER_PROCESS;
	uin.ut_pid = 4242;
	memcpy(uin.ut_id, "t1", 2);
	strcpy(uin.ut_line, "pts/1");
	strcpy(uin.ut_user, "tester");
	setutxent();
	assert(pututxline(&uin) != NULL);
	setutxent();
	struct utmpx qid = {0};
	qid.ut_type = USER_PROCESS;
	memcpy(qid.ut_id, "t1", 2);
	struct utmpx *found = getutxid(&qid);
	assert(found && found->ut_pid == 4242 && strcmp(found->ut_user, "tester") == 0);
	setutxent();
	struct utmpx qline = {0};
	strcpy(qline.ut_line, "pts/1");
	found = getutxline(&qline);
	assert(found && found->ut_pid == 4242);
	setutxent();
	found = getutxent();
	assert(found && found->ut_pid == 4242);
	endutxent();
	updwtmpx(wtpath, &uin);
	FILE *wf = fopen(wtpath, "rb");
	assert(wf != NULL);
	assert(fseek(wf, 0, SEEK_END) == 0);
	assert(ftell(wf) == (long)sizeof(struct utmpx));
	fclose(wf);

	/* utmpx: zeroed ut_id falls back to non-empty ut_line instead of clobbering */
	char ut2path[512];
	snprintf(ut2path, sizeof ut2path, "%s/utmp2", dir);
	unlink(ut2path);
	assert(utmpxname(ut2path) == 0);
	struct utmpx ua = {0}, ub = {0}, uc = {0}, udead = {0};
	ua.ut_type = USER_PROCESS;
	ua.ut_pid = 1001;
	strcpy(ua.ut_line, "ttyS0");
	strcpy(ua.ut_user, "alice");
	ub.ut_type = USER_PROCESS;
	ub.ut_pid = 1002;
	strcpy(ub.ut_line, "tty1");
	strcpy(ub.ut_user, "bob");
	uc.ut_type = USER_PROCESS;
	uc.ut_pid = 1003;
	strcpy(uc.ut_user, "carol");
	setutxent();
	assert(pututxline(&ua) != NULL);
	assert(pututxline(&ub) != NULL);
	assert(pututxline(&uc) != NULL);
	udead = ua;
	udead.ut_type = DEAD_PROCESS;
	assert(pututxline(&udead) != NULL);
	setutxent();
	int ut2_cnt = 0, seen_dead_s0 = 0, seen_tty1 = 0, seen_carol = 0;
	while ((found = getutxent()) != NULL) {
		ut2_cnt++;
		if (strcmp(found->ut_line, "ttyS0") == 0 && found->ut_type == DEAD_PROCESS && found->ut_pid == 1001)
			seen_dead_s0 = 1;
		else if (strcmp(found->ut_line, "tty1") == 0 && found->ut_type == USER_PROCESS && found->ut_pid == 1002)
			seen_tty1 = 1;
		else if (found->ut_line[0] == '\0' && found->ut_type == USER_PROCESS && found->ut_pid == 1003)
			seen_carol = 1;
	}
	assert(ut2_cnt == 3 && seen_dead_s0 && seen_tty1 && seen_carol);
	endutxent();

	/* strptime %s and %z formats */
	setenv("TZ", "UTC0", 1);
	tzset();
	struct tm tm = {0};
	char *p = strptime("1577836800", "%s", &tm);
	assert(p && *p == '\0' && tm.tm_year == 120 && tm.tm_mon == 0 && tm.tm_mday == 1);
	memset(&tm, 0, sizeof tm);
	assert(strptime("Z", "%z", &tm) != NULL && tm.tm_gmtoff == 0);
	memset(&tm, 0, sizeof tm);
	assert(strptime("-06", "%z", &tm) != NULL && tm.tm_gmtoff == -21600);
	memset(&tm, 0, sizeof tm);
	assert(strptime("-0530", "%z", &tm) != NULL && tm.tm_gmtoff == -19800);
	memset(&tm, 0, sizeof tm);
	assert(strptime("+02:00", "%z", &tm) != NULL && tm.tm_gmtoff == 7200);

	/* clone() with CLONE_THREAD | CLONE_CHILD_CLEARTID */
	void *cstack = malloc(32768);
	assert(cstack != NULL);
	clone_tid_clears = 1;
	clone_ran = 0;
	int ctid = clone(clone_worker, (char *)cstack + 32768,
	                 CLONE_THREAD | CLONE_VM | CLONE_SIGHAND |
	                 CLONE_CHILD_SETTID | CLONE_CHILD_CLEARTID,
	                 (void *)&clone_ran, NULL, NULL, (void *)&clone_tid_clears);
	assert(ctid > 0);
	while (__atomic_load_n(&clone_tid_clears, __ATOMIC_ACQUIRE) != 0)
		usleep(100);
	assert(__atomic_load_n(&clone_ran, __ATOMIC_ACQUIRE) == 1);
	free(cstack);

	/* memchr() PROT_NONE guard-page, alignment, high-bit, n==0, boundary checks */
	long ps = sysconf(_SC_PAGESIZE);
	unsigned char *base = mmap(NULL, (size_t)ps * 3, PROT_READ | PROT_WRITE,
	                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(base != MAP_FAILED);
	assert(mprotect(base, (size_t)ps, PROT_NONE) == 0);
	assert(mprotect(base + ps * 2, (size_t)ps, PROT_NONE) == 0);
	unsigned char *pg = base + ps;
	assert(memchr(base, 'x', 0) == NULL);
	for (size_t off = 0; off < 64; off++) {
		for (size_t n = 1; n <= 160; n++) {
			unsigned char *es = base + ps * 2 - n;
			memset(es, 'A', n);
			assert(memchr(es, 'Z', n) == NULL);
			es[n - 1] = 0x80;
			assert(memchr(es, 0x80, n) == es + n - 1);
			es[n - 1] = 'A';
		}
		memset(pg + off, 'B', 160);
		pg[off + 140] = 0xfd;
		assert(memchr(pg + off, 0xfd, 140) == NULL);
		assert(memchr(pg + off, 0xfd, 141) == pg + off + 140);
	}
	for (size_t off = 1; off <= 160; off++) {
		unsigned char *es = base + ps * 2 - off;
		memset(es, 'X', off);
		es[0] = '=';
		assert(memchr(es, '=', 4096) == es);
		if (off > 1) {
			es[0] = 'X';
			es[off - 1] = '=';
			assert(memchr(es, '=', 4096) == es + off - 1);
		}
	}
	munmap(base, (size_t)ps * 3);

	/* getaddrinfo_a / gai_suspend / gai_error / gai_cancel */
	struct addrinfo gai_hints = { .ai_family = AF_INET, .ai_flags = AI_NUMERICHOST };
	struct gaicb gcb1 = { .ar_name = "127.0.0.1", .ar_service = "80", .ar_request = &gai_hints };
	struct gaicb *glist1[1] = { &gcb1 };
	assert(getaddrinfo_a(GAI_WAIT, glist1, 1, NULL) == 0);
	assert(gai_error(&gcb1) == 0 && gcb1.ar_result != NULL);
	assert(gai_cancel(&gcb1) == EAI_ALLDONE);
	freeaddrinfo(gcb1.ar_result);
	struct gaicb gcb2 = { .ar_name = "127.0.0.1", .ar_service = "443", .ar_request = &gai_hints };
	struct gaicb *glist2[1] = { &gcb2 };
	assert(getaddrinfo_a(GAI_NOWAIT, glist2, 1, NULL) == 0);
	const struct gaicb *const slist[1] = { &gcb2 };
	struct timespec gts = { .tv_sec = 5, .tv_nsec = 0 };
	assert(gai_suspend(slist, 1, &gts) == 0);
	assert(gai_error(&gcb2) == 0 && gcb2.ar_result != NULL);
	assert(gai_cancel(&gcb2) == EAI_ALLDONE);
	freeaddrinfo(gcb2.ar_result);

	/* Math __*_finite wrappers & strtoq/strtouq */
	extern double __atan2_finite(double, double);
	extern double __pow_finite(double, double);
	extern double __exp_finite(double);
	extern double __log_finite(double);
	extern double __sqrt_finite(double);
	extern long long strtoq(const char *, char **, int);
	extern unsigned long long strtouq(const char *, char **, int);
	assert(__atan2_finite(1.0, 1.0) > 0.78 && __atan2_finite(1.0, 1.0) < 0.79);
	assert(__pow_finite(2.0, 5.0) == 32.0);
	assert(__exp_finite(0.0) == 1.0 && __log_finite(1.0) == 0.0 && __sqrt_finite(9.0) == 3.0);
	assert(strtoq("-123456789012", NULL, 10) == -123456789012LL);
	assert(strtouq("0xff", NULL, 0) == 255ULL);

	puts("M6_COMPAT_REG_OK");
	return 0;
}
EOF
	musl_cc -std=c11 -O2 -fno-builtin -Wall -Werror "$TMPD/m6_compat_reg_test.c" -o "$TMPD/m6_compat_reg_test"
	mkdir -p "$TMPD/m6_dir"
	expect_line "M6_COMPAT_REG_OK" run_dyn "$TMPD/m6_compat_reg_test" "$TMPD/m6_dir"
	musl_cc -static -std=c11 -O2 -fno-builtin -Wall -Werror "$TMPD/m6_compat_reg_test.c" -o "$TMPD/m6_compat_reg_test_stat"
	expect_line "M6_COMPAT_REG_OK" "$TMPD/m6_compat_reg_test_stat" "$TMPD/m6_dir"
	if [ -x "$PREFIX/bin/lovelibc-clang" ] && [ -n "$READELF_TOOL" ]; then
		lovelibc_cc -O2 -fno-builtin -fuse-ld=lld -Wall -Werror "$TMPD/m6_compat_reg_test.c" -o "$TMPD/m6_compat_reg_lc"
		"$READELF_TOOL" -l "$TMPD/m6_compat_reg_lc" | grep -q "ld-lovelibc-"
		expect_line "M6_COMPAT_REG_OK" "$TMPD/m6_compat_reg_lc" "$TMPD/m6_dir"
	fi

	# ldso path_open() must skip mismatched-architecture ELFs in mixed LD_LIBRARY_PATH
	mkdir -p "$TMPD/bad_arch" "$TMPD/good_arch"
	cat > "$TMPD/multi_good.c" <<'EOF'
int multi_skip_val(void) { return 42; }
EOF
	musl_cc -shared -fPIC -O2 "$TMPD/multi_good.c" -o "$TMPD/good_arch/libmulti_skip.so"
	if [ "$ARCH" = "i386" ]; then
		BAD_EI_CLASS=2; BAD_EMACH=62
	else
		BAD_EI_CLASS=1; BAD_EMACH=3
	fi
	LC_ALL=C awk -v ec="$BAD_EI_CLASS" -v em="$BAD_EMACH" 'BEGIN {
		printf "\x7fELF%c%c%c%c%c%c%c%c%c%c%c%c%c%c%c%c", ec,1,1,0,0,0,0,0,0,0,0,0,0,0,0,0;
		printf "%c%c%c%c%c%c%c%c%c%c%c%c%c%c%c%c", 3,0, em,0, 1,0,0,0, 0,0,0,0, 0,0,0,0;
		for (i = 0; i < 32; i++) printf "%c", 0;
	}' > "$TMPD/bad_arch/libmulti_skip.so"
	cat > "$TMPD/multi_host.c" <<'EOF'
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
int main(void) {
	void *h = dlopen("libmulti_skip.so", RTLD_NOW);
	assert(h != NULL);
	int (*fn)(void) = (int (*)(void))dlsym(h, "multi_skip_val");
	assert(fn != NULL && fn() == 42);
	assert(dlclose(h) == 0);
	puts("MULTI_SKIP_OK");
	return 0;
}
EOF
	musl_cc -O2 -Wall -Werror "$TMPD/multi_host.c" -o "$TMPD/multi_host" -ldl
	expect_line "MULTI_SKIP_OK" env LD_LIBRARY_PATH="$TMPD/bad_arch:$TMPD/good_arch" "$LIBC" "$TMPD/multi_host"

	cat > "$TMPD/empty_xopen_test.c" <<'EOF'
#define _XOPEN_SOURCE
#include <pthread.h>
#include <spawn.h>
int main(void) { return 0; }
EOF
	musl_cc -std=c11 -O2 -Wall -Werror "$TMPD/empty_xopen_test.c" -o "$TMPD/empty_xopen_test"
	run_dyn "$TMPD/empty_xopen_test"

	cat > "$TMPD/review_reg_test.c" <<'EOF'
#define _GNU_SOURCE
#define _ISOC23_SOURCE
#include <assert.h>
#include <ctype.h>
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <fenv.h>
#include <fnmatch.h>
#include <glob.h>
#include <gnu/libc-version.h>
#include <grp.h>
#include <iconv.h>
#include <langinfo.h>
#include <lastlog.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <regex.h>
#include <sched.h>
#include <spawn.h>
#include <stdalign.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/fanotify.h>
#include <sys/mman.h>
#include <sys/msg.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <utmp.h>
#include <wchar.h>

/* Header constants and layout assertions */
_Static_assert(NL_ARGMAX >= 64, "NL_ARGMAX raised");
_Static_assert(RE_DUP_MAX == 0x7fff, "RE_DUP_MAX aligned");
_Static_assert(REG_EEND == 14 && REG_ESIZE == 15 && REG_ERPAREN == 16, "REG_* constants");
#if !defined(__aarch64__) && !defined(__loongarch__) && !defined(__s390x__) && !defined(__or1k__)
_Static_assert(sizeof(struct lastlog) == 292 && alignof(struct lastlog) == 4, "struct lastlog ABI");
#endif
_Static_assert(SEEK_DATA == 3 && SEEK_HOLE == 4, "SEEK_DATA/SEEK_HOLE");
_Static_assert(AI_IDN == 0x40 && AI_CANONIDN == 0x80 && NI_IDN == 0x20, "IDN flags");
_Static_assert(GLOB_MAGCHAR == 0x100 && FNM_EXTMATCH == 0x20, "glob/fnmatch flags");
_Static_assert(LC_PAPER_MASK == (1 << LC_PAPER) && LC_IDENTIFICATION_MASK == (1 << LC_IDENTIFICATION), "LC_*_MASK");
_Static_assert(AT_HANDLE_FID == 0x200, "AT_HANDLE_FID");
_Static_assert(_UTSNAME_LENGTH == 65 && _UTSNAME_SYSNAME_LENGTH == 65, "_UTSNAME_*_LENGTH");
_Static_assert(NSS_BUFLEN_PASSWD == 1024 && NSS_BUFLEN_GROUP == 1024, "NSS_BUFLEN_*");
_Static_assert(AF_MCTP == 45 && PF_MCTP == 45 && PF_MAX == 46, "AF_MCTP/PF_MAX");
_Static_assert(SO_RCVMARK == 75 && SO_PASSPIDFD == 76 && SO_PEERPIDFD == 77 && SCM_PIDFD == 4, "pidfd sockopts");
_Static_assert(IP_LOCAL_PORT_RANGE == 51 && TCP_AO_ADD_KEY == 38 && TCP_AO_REPAIR == 42, "netinet opts");
_Static_assert(POLLREMOVE == 0x1000, "POLLREMOVE");
_Static_assert(RWF_ATOMIC == 0x40 && RWF_DONTCACHE == 0x80, "RWF_*");
_Static_assert(MADV_GUARD_INSTALL == 102 && MADV_GUARD_REMOVE == 103, "MADV_GUARD_*");
_Static_assert(MFD_NOEXEC_SEAL == 8U && MFD_EXEC == 16U, "MFD_*");
_Static_assert(MSG_COPY == 040000 && RTLD_BINDING_MASK == 3, "MSG_COPY/RTLD_BINDING_MASK");
_Static_assert(SHF_GNU_RETAIN == (1 << 21) && AT_RSEQ_FEATURE_SIZE == 27 && AT_RSEQ_ALIGN == 28, "ELF constants");
_Static_assert(GNU_PROPERTY_X86_FEATURE_1_IBT == 1U && GNU_PROPERTY_X86_FEATURE_1_SHSTK == 2U, "x86 property");
_Static_assert(PTRACE_SET_SYSCALL_INFO == 0x4212 && FAN_PRE_ACCESS == 0x100000, "ptrace/fanotify");
_Static_assert(_NL_CTYPE_CODESET_NAME == CODESET && _NL_MONETARY_CRNCYSTR == CRNCYSTR, "langinfo aliases");
_Static_assert(SPEED_MAX == 4294967295U && BAUD_MAX == SPEED_MAX, "SPEED_MAX/BAUD_MAX");

extern const int32_t **__ctype_toupper_loc(void);
extern const int32_t **__ctype_tolower_loc(void);
extern char *__gnu_basename(const char *);
extern char *__gnu_strerror_r(int, char *, size_t);
extern intmax_t __fromfp_int(double, int, unsigned int);
extern uintmax_t __ufromfp_int(double, int, unsigned int);

struct rw_ctx {
	pthread_rwlock_t *rw;
	volatile int started;
	volatile int acquired;
};

static void *rw_writer_fn(void *arg) {
	struct rw_ctx *c = (struct rw_ctx *)arg;
	__atomic_store_n(&c->started, 1, __ATOMIC_RELEASE);
	assert(pthread_rwlock_wrlock(c->rw) == 0);
	__atomic_store_n(&c->acquired, 1, __ATOMIC_RELEASE);
	assert(pthread_rwlock_unlock(c->rw) == 0);
	return NULL;
}

int main(void) {
	/* 1. C-locale ctype toupper/tolower tables for -128..255 and EOF */
	const int32_t *up = *__ctype_toupper_loc();
	const int32_t *lo = *__ctype_tolower_loc();
	assert(up[-1] == -1 && lo[-1] == -1);
	for (int i = -128; i <= -2; i++) {
		assert(up[i] == (i & 0xff));
		assert(lo[i] == (i & 0xff));
	}
	for (int i = 128; i <= 255; i++) {
		assert(up[i] == i);
		assert(lo[i] == i);
	}
	assert(up['a'] == 'A' && lo['Z'] == 'z');

	/* 2. Literal baud termios helpers + legacy cf*speed */
	struct termios tio;
	memset(&tio, 0, sizeof tio);
	assert(cfsetbaud(&tio, 115200) == 0);
	assert(cfgetobaud(&tio) == 115200 && cfgetibaud(&tio) == 115200);
	assert(cfsetobaud(&tio, 123456) == 0 && cfgetobaud(&tio) == 123456);
	assert(cfsetibaud(&tio, 234567) == 0 && cfgetibaud(&tio) == 234567);
	assert(cfsetibaud(&tio, 0) == 0 && cfgetibaud(&tio) == 0);
	assert(cfsetospeed(&tio, B38400) == 0 && cfgetospeed(&tio) == B38400 && cfgetobaud(&tio) == 38400);

	/* 3. Versioned symbol dispatch via dlvsym */
#ifndef STATIC_BUILD
	assert(dlvsym(RTLD_DEFAULT, "cfsetospeed", "GLIBC_2.42") == (void *)&cfsetobaud);
	assert(dlvsym(RTLD_DEFAULT, "cfgetospeed", "GLIBC_2.42") == (void *)&cfgetobaud);
	assert(dlvsym(RTLD_DEFAULT, "cfsetispeed", "GLIBC_2.42") == (void *)&cfsetibaud);
	assert(dlvsym(RTLD_DEFAULT, "cfgetispeed", "GLIBC_2.42") == (void *)&cfgetibaud);
	assert(dlvsym(RTLD_DEFAULT, "cfsetspeed", "GLIBC_2.42") == (void *)&cfsetbaud);
	assert(dlvsym(RTLD_DEFAULT, "cfsetospeed", "GLIBC_2.2.5") == (void *)&cfsetospeed);
	assert(dlvsym(RTLD_DEFAULT, "strerror_r", "GLIBC_2.2.5") == (void *)&__gnu_strerror_r);
	char *(*vbase)(const char *) = (char *(*)(const char *))dlvsym(RTLD_DEFAULT, "basename", "GLIBC_2.2.5");
	assert(vbase == __gnu_basename);
	assert(strcmp(vbase("/a/b/"), "") == 0);
	assert(strcmp(vbase("/a/b"), "b") == 0);
	intmax_t (*vfromfp)(double, int, unsigned int) =
		(intmax_t (*)(double, int, unsigned int))dlvsym(RTLD_DEFAULT, "fromfp", "GLIBC_2.25");
	assert(vfromfp == __fromfp_int);
	assert(vfromfp(2.75, FP_INT_TOWARDZERO, 8) == 2);
	assert(vfromfp(-3.75, FP_INT_TOWARDZERO, 8) == -3);
	uintmax_t (*vufromfp)(double, int, unsigned int) =
		(uintmax_t (*)(double, int, unsigned int))dlvsym(RTLD_DEFAULT, "ufromfp", "GLIBC_2.42");
	assert(vufromfp == __ufromfp_int);
	assert(vufromfp(5.25, FP_INT_TONEAREST, 8) == 5);
	assert(dlvsym(RTLD_DEFAULT, "fromfp", "GLIBC_2.43") == (void *)&fromfp);
#endif

	/* 4. printf C23 %b/%B, %wN/%wfN, positional args > 9, wide printf */
	char buf[128];
	const char *volatile f_bin1 = "%b %#b %#B %#b";
	const char *volatile f_bin2 = "%08b %llb";
	const char *volatile f_wmod = "%w8d %w16u %w32x %w64d %wf32u %wf64b%w32n";
	const char *volatile f_wbad = "%w12d";
	const char *volatile f_pos1 = "%15$d:%10$d:%1$d";
	const char *volatile f_pos2 = "%11$*12$.*13$d";
	assert(snprintf(buf, sizeof buf, f_bin1, 5U, 5U, 10U, 0U) > 0);
	assert(strcmp(buf, "101 0b101 0B1010 0") == 0);
	assert(snprintf(buf, sizeof buf, f_bin2, 6U, (1ULL << 40)) > 0);
	assert(strcmp(buf, "00000110 10000000000000000000000000000000000000000") == 0);
	int32_t wn = 0;
	assert(snprintf(buf, sizeof buf, f_wmod,
		(int8_t)-7, (uint16_t)65530U, (uint32_t)0xdeadbeefU, (int64_t)-123456789012LL,
		(uint_fast32_t)42U, (uint_fast64_t)9ULL, &wn) == wn);
	assert(strcmp(buf, "-7 65530 deadbeef -123456789012 42 1001") == 0);
	errno = 0;
	assert(snprintf(buf, sizeof buf, f_wbad, 1) < 0 && errno == EINVAL);
	assert(snprintf(buf, sizeof buf, f_pos1,
		1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15) > 0);
	assert(strcmp(buf, "15:10:1") == 0);
	assert(snprintf(buf, sizeof buf, f_pos2,
		1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 42, 6, 4) > 0);
	assert(strcmp(buf, "  0042") == 0);
	wchar_t wbuf[64];
	const wchar_t *volatile wf_1 = L"%#B %w32d";
	const wchar_t *volatile wf_2 = L"%12$d:%1$d";
	assert(swprintf(wbuf, 64, wf_1, 5U, -9) > 0);
	assert(wcscmp(wbuf, L"0B101 -9") == 0);
	assert(swprintf(wbuf, 64, wf_2, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 120) > 0);
	assert(wcscmp(wbuf, L"120:1") == 0);

	/* 5. gnu_get_libc_version & confstr */
	assert(strcmp(gnu_get_libc_version(), "2.44") == 0);
	assert(confstr(_CS_GNU_LIBC_VERSION, buf, sizeof buf) == sizeof("glibc 2.44"));
	assert(strcmp(buf, "glibc 2.44") == 0);
	assert(confstr(_CS_GNU_LIBPTHREAD_VERSION, buf, sizeof buf) == sizeof("NPTL 2.44"));
	assert(strcmp(buf, "NPTL 2.44") == 0);
	assert(confstr(1149, buf, sizeof buf) == 1 && buf[0] == '\0');
	errno = 0;
	assert(confstr(1150, buf, sizeof buf) == 0 && errno == EINVAL);
	errno = 0;
	assert(confstr(1151, buf, sizeof buf) == 0 && errno == EINVAL);
	errno = 0;
	assert(confstr(-1, buf, sizeof buf) == 0 && errno == EINVAL);

	/* 6. sysconf recognized range returns -1 without EINVAL; invalid returns EINVAL */
	for (int sc = 0; sc <= _SC_SIGSTKSZ; sc++) {
		errno = 0;
		long v = sysconf(sc);
		assert(!(v == -1 && errno == EINVAL));
	}
	assert(sysconf(_SC_CHAR_BIT) == CHAR_BIT);
	assert(sysconf(_SC_NL_ARGMAX) == NL_ARGMAX);
	errno = 0;
	assert(sysconf(-1) == -1 && errno == EINVAL);
	errno = 0;
	assert(sysconf(99999) == -1 && errno == EINVAL);

	/* 7. POSIX regcomp with RE_DUP_MAX == 0x7fff, real-world patterns, REG_ESIZE cap & REG_EEND */
	regex_t re;
	assert(regcomp(&re, "^a\\{1,300\\}$", 0) == 0);
	char a300[302];
	memset(a300, 'a', 300);
	a300[300] = '\0';
	assert(regexec(&re, a300, 0, NULL, 0) == 0);
	a300[300] = 'a';
	a300[301] = '\0';
	assert(regexec(&re, a300, 0, NULL, 0) == REG_NOMATCH);
	regfree(&re);
	assert(regcomp(&re, "^[[:alnum:]._%+-]{1,64}@[[:alnum:].-]{1,253}\\.[[:alpha:]]{2,63}$", REG_EXTENDED) == 0);
	assert(regexec(&re, "user.name+tag@example.org", 0, NULL, 0) == 0);
	assert(regexec(&re, "not-an-email", 0, NULL, 0) == REG_NOMATCH);
	regfree(&re);
	assert(regcomp(&re, "^([a-z]{2,40},){20}$", REG_EXTENDED) == 0);
	assert(regexec(&re, "ab,cd,ef,gh,ij,kl,mn,op,qr,st,uv,wx,yz,aa,bb,cc,dd,ee,ff,gg,", 0, NULL, 0) == 0);
	assert(regexec(&re, "ab,cd,", 0, NULL, 0) == REG_NOMATCH);
	regfree(&re);
	char *alt1000 = malloc(8192);
	assert(alt1000 != NULL);
	size_t alt_pos = 0;
	for (int i = 0; i < 1000; i++)
		alt_pos += (size_t)snprintf(alt1000 + alt_pos, 8192 - alt_pos, "%sw%d", i ? "|" : "", i);
	assert(regcomp(&re, alt1000, REG_EXTENDED) == 0);
	assert(regexec(&re, "w999", 0, NULL, 0) == 0);
	assert(regexec(&re, "zzz", 0, NULL, 0) == REG_NOMATCH);
	regfree(&re);
	free(alt1000);
	assert(regcomp(&re, "^.{0,1000}$", REG_EXTENDED) == 0);
	assert(regexec(&re, "hello", 0, NULL, 0) == 0);
	regfree(&re);
	assert(regcomp(&re, "a\\{1,4000\\}", 0) == REG_ESIZE);
	assert(regcomp(&re, "a\\{1,32767\\}", 0) == REG_ESIZE);
	assert(regcomp(&re, "\\(a\\{1,255\\}\\)\\{1,255\\}", 0) == REG_ESIZE);
	assert(regcomp(&re, "a{1,4000}", REG_EXTENDED) == REG_ESIZE);
	assert(regcomp(&re, "a{1,32767}", REG_EXTENDED) == REG_ESIZE);
	assert(regcomp(&re, "(a{1,255}){1,255}", REG_EXTENDED) == REG_ESIZE);
	assert(regcomp(&re, "a\\{1,32768\\}", 0) == REG_BADBR);
	assert(regerror(REG_EEND, NULL, buf, sizeof buf) > 1);
	assert(regerror(REG_ESIZE, NULL, buf, sizeof buf) > 1);

	/* 8. PTHREAD_RWLOCK_WRITER_NONRECURSIVE_INITIALIZER_NP offset & writer preference */
	pthread_rwlock_t wr_rw = PTHREAD_RWLOCK_WRITER_NONRECURSIVE_INITIALIZER_NP;
	const unsigned char *rwb = (const unsigned char *)&wr_rw;
	assert(rwb[sizeof(long) == 8 ? 48 : 24] == PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP);
	assert(pthread_rwlock_rdlock(&wr_rw) == 0);
	struct rw_ctx rwc = { .rw = &wr_rw, .started = 0, .acquired = 0 };
	pthread_t wth;
	assert(pthread_create(&wth, NULL, rw_writer_fn, &rwc) == 0);
	while (!__atomic_load_n(&rwc.started, __ATOMIC_ACQUIRE))
		usleep(100);
	int blocked_reader = 0;
	for (int i = 0; i < 200; i++) {
		if (pthread_rwlock_tryrdlock(&wr_rw) == EBUSY) {
			blocked_reader = 1;
			break;
		}
		assert(pthread_rwlock_unlock(&wr_rw) == 0);
		usleep(1000);
	}
	assert(blocked_reader == 1);
	assert(pthread_rwlock_unlock(&wr_rw) == 0);
	assert(pthread_join(wth, NULL) == 0);
	assert(__atomic_load_n(&rwc.acquired, __ATOMIC_ACQUIRE) == 1);
	assert(pthread_rwlock_destroy(&wr_rw) == 0);

	/* 9. posix_spawnattr_{get,set}sched{param,policy} + spawn */
	posix_spawnattr_t sa;
	assert(posix_spawnattr_init(&sa) == 0);
	struct sched_param sp_in = { .sched_priority = 0 }, sp_out = { .sched_priority = 99 };
	assert(posix_spawnattr_setschedparam(&sa, &sp_in) == 0);
	assert(posix_spawnattr_getschedparam(&sa, &sp_out) == 0 && sp_out.sched_priority == 0);
	assert(posix_spawnattr_setschedpolicy(&sa, SCHED_BATCH) == 0);
	int pol = -1;
	assert(posix_spawnattr_getschedpolicy(&sa, &pol) == 0 && pol == SCHED_BATCH);
	assert(posix_spawnattr_setschedpolicy(&sa, 9999) == EINVAL);
	assert(posix_spawnattr_setflags(&sa, POSIX_SPAWN_SETSCHEDULER) == 0);
	pid_t spid = 0;
	char *sargv[] = { "true", NULL };
	assert(posix_spawnp(&spid, "true", NULL, &sa, sargv, environ) == 0);
	int sst = 0;
	assert(waitpid(spid, &sst, 0) == spid && WIFEXITED(sst) && WEXITSTATUS(sst) == 0);
	posix_spawnattr_destroy(&sa);

	/* 10. iconv //TRANSLIT & //IGNORE */
	iconv_t cd = iconv_open("ASCII//TRANSLIT", "UTF-8");
	assert(cd != (iconv_t)-1);
	char in1[] = "caf\xc3\xa9 \xc3\xa6\xc5\x93\xc3\x9f \xe2\x82\xac\xe2\x80\x94\xe2\x80\xa6";
	char out1[64];
	char *ip = in1, *op = out1;
	size_t il = sizeof(in1) - 1, ol = sizeof(out1) - 1;
	size_t rc = iconv(cd, &ip, &il, &op, &ol);
	*op = '\0';
	assert(rc != (size_t)-1 && strcmp(out1, "cafe aeoess EUR--...") == 0);
	iconv_close(cd);
	cd = iconv_open("ASCII//IGNORE", "UTF-8");
	assert(cd != (iconv_t)-1);
	char in2[] = "a\xe2\x98\x83" "b";
	ip = in2; il = sizeof(in2) - 1; op = out1; ol = sizeof(out1) - 1;
	rc = iconv(cd, &ip, &il, &op, &ol);
	*op = '\0';
	assert(rc != (size_t)-1 && strcmp(out1, "ab") == 0);
	iconv_close(cd);

	/* 11. iconv CP932 extensions vs plain SHIFT_JIS */
	cd = iconv_open("UTF-8", "CP932");
	assert(cd != (iconv_t)-1);
	char cp_in[] = "\x87\x40\xed\x40\xfa\x40\xfb\xfc\xf0\x40\x81\x60";
	char cp_out[64];
	ip = cp_in; il = sizeof(cp_in) - 1; op = cp_out; ol = sizeof(cp_out) - 1;
	rc = iconv(cd, &ip, &il, &op, &ol);
	*op = '\0';
	assert(rc == 0 && il == 0 && strcmp(cp_out,
		"\xe2\x91\xa0\xe7\xba\x8a\xe2\x85\xb0\xe9\xab\x99\xee\x80\x80\xef\xbd\x9e") == 0);
	iconv_close(cd);

	cd = iconv_open("CP932", "UTF-8");
	assert(cd != (iconv_t)-1);
	char cp_back[32];
	ip = cp_out; il = strlen(cp_out); op = cp_back; ol = sizeof(cp_back);
	rc = iconv(cd, &ip, &il, &op, &ol);
	assert(rc == 0 && il == 0 && (size_t)(op - cp_back) == 12 &&
		memcmp(cp_back, "\x87\x40\xfa\x5c\xfa\x40\xfb\xfc\xf0\x40\x81\x60", 12) == 0);
	iconv_close(cd);

	cd = iconv_open("UTF-8", "SHIFT_JIS");
	assert(cd != (iconv_t)-1);
	char sj_bad[] = "\x87\x40";
	ip = sj_bad; il = 2; op = cp_out; ol = sizeof(cp_out);
	errno = 0;
	rc = iconv(cd, &ip, &il, &op, &ol);
	assert(rc == (size_t)-1 && errno == EILSEQ);
	iconv_close(cd);

	puts("REVIEW_REG_OK");
	return 0;
}
EOF
	musl_cc -std=c11 -O2 -Wall -Wextra -Werror "$TMPD/review_reg_test.c" -o "$TMPD/review_reg_test" -lpthread -ldl -lm
	expect_line "REVIEW_REG_OK" run_dyn "$TMPD/review_reg_test"
	musl_cc -static -DSTATIC_BUILD -std=c11 -O2 -Wall -Wextra -Werror "$TMPD/review_reg_test.c" -o "$TMPD/review_reg_test_stat" -lpthread -lm
	expect_line "REVIEW_REG_OK" "$TMPD/review_reg_test_stat"

	printf "verify-compat: PASS (%s: symbols + dyn/static smoke)\n" "$ARCH"
else
	# ------------------------------------------------------------------------
	# Section 6: Cross / QEMU i386 64-bit time_t & Legacy 32-bit Stat ABI Suite
	# ------------------------------------------------------------------------
	if [ "$ARCH" = "i386" ] && [ -x "$PREFIX/bin/musl-clang" ]; then
		I386_RUN=""
		if [ "$HOST_ARCH" = "i386" ] || [ "$HOST_ARCH" = "i686" ]; then
			I386_RUN="env"
		elif command -v qemu-i386 >/dev/null 2>&1; then
			I386_RUN="qemu-i386"
		fi
		if [ -n "$I386_RUN" ]; then
			I386_TMPD="$WORK_TMP/i386"
			mkdir -p "$I386_TMPD"
			cat > "$I386_TMPD/time64_i386.c" <<'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

struct abi_ts64 {
	int64_t tv_sec;
	int32_t tv_nsec;
	int32_t __pad;
};

struct abi_stat64_time64 {
	uint64_t st_dev;
	uint64_t st_ino;
	uint32_t st_mode;
	uint32_t st_nlink;
	uint32_t st_uid;
	uint32_t st_gid;
	uint64_t st_rdev;
	int64_t st_size;
	int32_t st_blksize;
	int64_t st_blocks;
	struct abi_ts64 st_atim;
	struct abi_ts64 st_mtim;
	struct abi_ts64 st_ctim;
};

struct abi_tv64 {
	int64_t tv_sec;
	int64_t tv_usec;
};

struct abi_rusage64 {
	struct abi_tv64 ru_utime;
	struct abi_tv64 ru_stime;
	long ru_fields[14];
};

struct abi_shmid_ds64 {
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

_Static_assert(sizeof(time_t) == 8, "time_t must be 64-bit");
_Static_assert(sizeof(struct timeval) == 16, "timeval must be 16 bytes");
_Static_assert(sizeof(struct abi_stat64_time64) == 108, "abi_stat64_time64 size");
_Static_assert(offsetof(struct abi_stat64_time64, st_ino) == 8, "st_ino offset");
_Static_assert(offsetof(struct abi_stat64_time64, st_size) == 40, "st_size offset");
_Static_assert(offsetof(struct abi_stat64_time64, st_blksize) == 48, "st_blksize offset");
_Static_assert(offsetof(struct abi_stat64_time64, st_blocks) == 52, "st_blocks offset");
_Static_assert(offsetof(struct abi_stat64_time64, st_atim) == 60, "st_atim offset");
_Static_assert(offsetof(struct abi_stat64_time64, st_mtim) == 76, "st_mtim offset");
_Static_assert(offsetof(struct abi_stat64_time64, st_ctim) == 92, "st_ctim offset");
_Static_assert(sizeof(struct abi_rusage64) == 88, "abi_rusage64 size");
_Static_assert(offsetof(struct abi_rusage64, ru_fields) == 32, "ru_fields offset");
_Static_assert(sizeof(struct abi_shmid_ds64) == 84, "abi_shmid_ds64 size");
_Static_assert(offsetof(struct abi_shmid_ds64, shm_atime) == 40, "shm_atime offset");
_Static_assert(offsetof(struct abi_shmid_ds64, shm_dtime) == 48, "shm_dtime offset");
_Static_assert(offsetof(struct abi_shmid_ds64, shm_ctime) == 56, "shm_ctime offset");
_Static_assert(offsetof(struct abi_shmid_ds64, shm_cpid) == 64, "shm_cpid offset");
_Static_assert(offsetof(struct abi_shmid_ds64, shm_lpid) == 68, "shm_lpid offset");
_Static_assert(offsetof(struct abi_shmid_ds64, shm_nattch) == 72, "shm_nattch offset");

extern int __stat64_time64(const char *, struct abi_stat64_time64 *);
extern int __fstat64_time64(int, struct abi_stat64_time64 *);
extern int __lstat64_time64(const char *, struct abi_stat64_time64 *);
extern int __fstatat64_time64(int, const char *, struct abi_stat64_time64 *, int);
extern int __getrusage64(int, struct abi_rusage64 *);
extern int __shmctl64(int, int, void *);
extern int __gettimeofday64(struct timeval *, void *);
extern int __select64(int, fd_set *, fd_set *, fd_set *, struct timeval *);
extern int __fcntl_time64(int, int, ...);
extern int __prctl_time64(int, ...);
extern void __register_frame(const void *);
extern void __deregister_frame(const void *);
extern int __rlim32_getrlimit(int, void *);
extern int __rlim32_setrlimit(int, const void *);
extern int __xstat(int, const char *, void *);
extern int __lxstat(int, const char *, void *);
extern int __fxstat(int, int, void *);
extern int __fxstatat(int, int, const char *, void *, int);
extern int __abi32_stat(const char *, void *);
extern int __abi32_lstat(const char *, void *);
extern int __abi32_fstat(int, void *);
extern int __abi32_fstatat(int, const char *, void *, int);
extern int __abi32_statfs(const char *, void *);
extern int __abi32_fstatfs(int, void *);
extern int __abi32_statvfs(const char *, void *);
extern int __abi32_fstatvfs(int, void *);
extern int __abi32_ftruncate(int, int32_t);
extern int32_t __abi32_lseek(int, int32_t, int);
extern void *__abi32_mmap(void *, size_t, int, int, int, int32_t);

int main(int argc, char **argv) {
	assert(argc >= 2);
	char fpath[512], lpath[512];
	snprintf(fpath, sizeof fpath, "%s/t64_file", argv[1]);
	snprintf(lpath, sizeof lpath, "%s/t64_link", argv[1]);
	int fd = open(fpath, O_CREAT | O_RDWR | O_TRUNC, 0644);
	assert(fd >= 0);
	assert(write(fd, "hello64", 7) == 7);
	assert(symlink(fpath, lpath) == 0);

	struct stat st_nat;
	assert(stat(fpath, &st_nat) == 0);

	struct abi_stat64_time64 s1 = {0}, s2 = {0}, s3 = {0}, s4 = {0};
	assert(__stat64_time64(fpath, &s1) == 0);
	assert(__fstat64_time64(fd, &s2) == 0);
	assert(__lstat64_time64(lpath, &s3) == 0);
	assert(__fstatat64_time64(AT_FDCWD, fpath, &s4, 0) == 0);
	assert(s1.st_size == 7 && s2.st_size == 7 && s4.st_size == 7);
	assert(S_ISREG(s1.st_mode) && S_ISLNK(s3.st_mode));
	assert(s1.st_ino == st_nat.st_ino && s2.st_ino == st_nat.st_ino && s4.st_ino == st_nat.st_ino);
	assert(s1.st_mtim.tv_sec == st_nat.st_mtim.tv_sec);
	errno = 0;
	assert(__stat64_time64(fpath, NULL) == -1 && errno == EFAULT);

	assert(__fcntl_time64(fd, F_SETFD, FD_CLOEXEC) == 0);
	assert((__fcntl_time64(fd, F_GETFD) & FD_CLOEXEC) != 0);
	struct flock fl = { .l_type = F_WRLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 7 };
	assert(__fcntl_time64(fd, F_SETLK, &fl) == 0);
	fl.l_type = F_UNLCK;
	assert(__fcntl_time64(fd, F_SETLK, &fl) == 0);
	close(fd);

	struct abi_rusage64 ru64 = {0};
	assert(__getrusage64(RUSAGE_SELF, &ru64) == 0);
	assert(ru64.ru_utime.tv_sec >= 0 && ru64.ru_fields[0] > 0);
	errno = 0;
	assert(__getrusage64(RUSAGE_SELF, NULL) == -1 && errno == EFAULT);

	int shmid = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600);
	assert(shmid >= 0);
	struct abi_shmid_ds64 ds64 = {0};
	assert(__shmctl64(shmid, IPC_STAT, &ds64) == 0);
	assert(ds64.shm_segsz == 4096 && ds64.shm_cpid == getpid() && ds64.shm_ctime > 1700000000LL);
	ds64.shm_perm.mode = 0640;
	assert(__shmctl64(shmid, IPC_SET, &ds64) == 0);
	memset(&ds64, 0, sizeof ds64);
	assert(__shmctl64(shmid, IPC_STAT, &ds64) == 0);
	assert((ds64.shm_perm.mode & 0777) == 0640);
	assert(__shmctl64(shmid, IPC_RMID, NULL) == 0);

	struct timeval tv = {0};
	assert(__gettimeofday64(&tv, NULL) == 0 && tv.tv_sec > 1700000000LL);

	int pfd[2];
	assert(pipe(pfd) == 0);
	assert(write(pfd[1], "x", 1) == 1);
	fd_set rfds;
	FD_ZERO(&rfds);
	FD_SET(pfd[0], &rfds);
	struct timeval stv = { .tv_sec = 1, .tv_usec = 0 };
	assert(__select64(pfd[0] + 1, &rfds, NULL, NULL, &stv) == 1 && FD_ISSET(pfd[0], &rfds));
	close(pfd[0]);
	close(pfd[1]);

	char pname[16] = {0};
	assert(__prctl_time64(PR_GET_NAME, pname, 0, 0, 0) == 0 && pname[0] != 0);

	static const unsigned int eh_zero = 0;
	__register_frame(&eh_zero);
	__deregister_frame(&eh_zero);

	/* Legacy i386 non-LFS / time32 exact-size and guard-byte checks */
	unsigned char st64_g[96 + 16];
	memset(st64_g, 0xA5, sizeof st64_g);
#ifdef stat64
#undef stat64
#endif
	extern int stat64(const char *, void *);
	assert(stat64(fpath, st64_g) == 0);
	for (size_t i = 96; i < sizeof st64_g; i++)
		assert(st64_g[i] == 0xA5);

	unsigned char st32_g[88 + 16];
	memset(st32_g, 0x5A, sizeof st32_g);
	assert(__xstat(3, fpath, st32_g) == 0);
	for (size_t i = 88; i < sizeof st32_g; i++)
		assert(st32_g[i] == 0x5A);
	int32_t sz32;
	memcpy(&sz32, st32_g + 44, 4);
	assert(sz32 == 7);
	memset(st32_g, 0x5A, sizeof st32_g);
	assert(__abi32_stat(fpath, st32_g) == 0);
	for (size_t i = 88; i < sizeof st32_g; i++)
		assert(st32_g[i] == 0x5A);

	unsigned char sfs32_g[64 + 16];
	memset(sfs32_g, 0x3C, sizeof sfs32_g);
	assert(__abi32_statfs(argv[1], sfs32_g) == 0);
	for (size_t i = 64; i < sizeof sfs32_g; i++)
		assert(sfs32_g[i] == 0x3C);

	unsigned char svfs32_g[72 + 16];
	memset(svfs32_g, 0x4D, sizeof svfs32_g);
	assert(__abi32_statvfs(argv[1], svfs32_g) == 0);
	for (size_t i = 72; i < sizeof svfs32_g; i++)
		assert(svfs32_g[i] == 0x4D);

	uint32_t rl32[4] = { 0, 0, 0x55667788U, 0x11223344U };
	assert(__rlim32_getrlimit(RLIMIT_NOFILE, rl32) == 0);
	assert(rl32[2] == 0x55667788U && rl32[3] == 0x11223344U);
	assert(rl32[0] > 0 && rl32[1] >= rl32[0]);
	uint32_t orig_soft = rl32[0];
	if (orig_soft > 64) {
		rl32[0] = 64;
		assert(__rlim32_setrlimit(RLIMIT_NOFILE, rl32) == 0);
		rl32[0] = 0;
		assert(__rlim32_getrlimit(RLIMIT_NOFILE, rl32) == 0 && rl32[0] == 64);
		rl32[0] = orig_soft;
		assert(__rlim32_setrlimit(RLIMIT_NOFILE, rl32) == 0);
	}

	char offp[512];
	snprintf(offp, sizeof offp, "%s/off32_file", argv[1]);
	int ofd = open(offp, O_CREAT | O_RDWR | O_TRUNC, 0644);
	assert(ofd >= 0);
	assert(__abi32_ftruncate(ofd, 4096) == 0);
	assert(__abi32_lseek(ofd, 128, SEEK_SET) == 128);
	void *om = __abi32_mmap(NULL, 4096, 3, 1, ofd, 0);
	assert(om != (void *)-1);
	((unsigned char *)om)[128] = 0x7A;
	unsigned char ch = 0;
	assert(read(ofd, &ch, 1) == 1 && ch == 0x7A);
	assert(__abi32_lseek(ofd, 0, SEEK_END) == 4096);
	close(ofd);

	puts("I386_TIME64_OK");
	return 0;
}
EOF
			if [ -n "$READELF_TOOL" ]; then
				! "$READELF_TOOL" -r "$LIBC" | grep -q "TLS_DTPMOD"
			fi
			musl_cc -O2 -Wall -Werror -Wl,--image-base=0x08048000 "$I386_TMPD/time64_i386.c" -o "$I386_TMPD/time64_i386"
			expect_line "I386_TIME64_OK" $I386_RUN "$LIBC" "$I386_TMPD/time64_i386" "$I386_TMPD"
		fi
	fi
	printf "verify-compat: PASS (%s: symbols verified)\n" "$ARCH"
fi
