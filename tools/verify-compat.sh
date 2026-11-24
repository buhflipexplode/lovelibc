#!/bin/sh
set -eu

PREFIX="${1:-${LOVELIBC_PREFIX:-/usr/local/musl}}"
LIB="$PREFIX/lib"
INC="$PREFIX/include"
LIBC="$LIB/libc.so"
LIBA="$LIB/libc.a"

if [ ! -f "$LIBC" ] || [ ! -f "$LIBA" ] || [ ! -f "$INC/dlfcn.h" ]; then
	printf "verify-compat: invalid install prefix: %s\n" "$PREFIX" >&2
	exit 1
fi

NM_TOOL=""
if command -v llvm-nm >/dev/null 2>&1; then
	NM_TOOL="llvm-nm"
elif command -v nm >/dev/null 2>&1; then
	NM_TOOL="nm"
else
	printf "verify-compat: nm or llvm-nm required\n" >&2
	exit 1
fi

ARCH="unknown"
if command -v llvm-readelf >/dev/null 2>&1; then
	MACH="$(llvm-readelf -h "$LIBC" 2>/dev/null | awk -F: '/Machine:/ {print $2}')"
elif command -v readelf >/dev/null 2>&1; then
	MACH="$(readelf -h "$LIBC" 2>/dev/null | awk -F: '/Machine:/ {print $2}')"
else
	MACH="$(uname -m)"
fi

case "$MACH" in
	*AArch64*|*aarch64*) ARCH="aarch64" ;;
	*X86-64*|*x86_64*) ARCH="x86_64" ;;
esac

DYNSYMS="$($NM_TOOL -D --defined-only "$LIBC" | awk '{print $NF}')"
ARCHSYMS="$($NM_TOOL --defined-only "$LIBA" 2>/dev/null | awk '{print $NF}')"

check_sym() {
	sym="$1"
	printf "%s\n" "$DYNSYMS" | grep -qx "$sym" || {
		printf "verify-compat: missing %s in %s\n" "$sym" "$LIBC" >&2
		exit 1
	}
	printf "%s\n" "$ARCHSYMS" | grep -qx "$sym" || {
		printf "verify-compat: missing %s in %s\n" "$sym" "$LIBA" >&2
		exit 1
	}
}

for sym in \
	_dl_find_object __libc_single_threaded __pthread_key_create \
	__open_2 __open64_2 __openat_2 __openat64_2 \
	__syslog_chk __vsyslog_chk \
	arc4random arc4random_buf arc4random_uniform \
	closefrom free_sized free_aligned_sized \
	strtof128 strtof128_l strfromf128 \
	parse_printf_format __res_state res_ninit res_nclose \
	__gnu_strerror_r gamma gammaf gammal
do
	check_sym "$sym"
done

if [ "$ARCH" = "x86_64" ]; then
	check_sym "_ZGVbN2v_sin"
	check_sym "_ZGVdN4v_sin"
elif [ "$ARCH" = "aarch64" ]; then
	check_sym "_ZGVnN2v_sin"
	check_sym "_ZGVnN4v_cosf"
fi

HOST_ARCH="$(uname -m)"
RUN_NATIVE=0
if [ "$ARCH" = "x86_64" ] && [ "$HOST_ARCH" = "x86_64" ] && [ -x "$PREFIX/bin/musl-clang" ]; then
	RUN_NATIVE=1
fi

if [ "$RUN_NATIVE" -eq 1 ]; then
	TMPD="$(mktemp -d)"
	trap 'rm -rf "$TMPD"' EXIT
	cat > "$TMPD/smoke.c" <<'EOF'
#define _GNU_SOURCE
#define _ISOC23_SOURCE
#include <assert.h>
#include <dlfcn.h>
#include <math.h>
#include <printf.h>
#include <pthread.h>
#include <resolv.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/single_threaded.h>
#include <unistd.h>

extern int __pthread_key_create(pthread_key_t *, void (*)(void *));
extern double gamma(double);

static void *thr_fn(void *arg) {
	(void)arg;
	assert(__libc_single_threaded == 0);
	return NULL;
}

int main(void) {
#ifndef STATIC_BUILD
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

	pthread_t th;
	assert(pthread_create(&th, NULL, thr_fn, NULL) == 0);
	assert(pthread_join(th, NULL) == 0);
	assert(__libc_single_threaded == 0);
	return 0;
}
EOF
	"$PREFIX/bin/musl-clang" -O2 -D_FORTIFY_SOURCE=2 "$TMPD/smoke.c" -o "$TMPD/smoke_dyn" -lpthread -ldl -lm
	"$LIBC" "$TMPD/smoke_dyn"
	"$PREFIX/bin/musl-clang" -O2 -D_FORTIFY_SOURCE=2 -DSTATIC_BUILD -static "$TMPD/smoke.c" -o "$TMPD/smoke_sta" -lpthread -lm
	"$TMPD/smoke_sta"
	printf "verify-compat: PASS (%s: symbols + dyn/static smoke)\n" "$ARCH"
else
	printf "verify-compat: PASS (%s: symbols verified)\n" "$ARCH"
fi
