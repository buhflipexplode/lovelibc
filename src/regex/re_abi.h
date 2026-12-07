#ifndef LOVELIBC_RE_ABI_H
#define LOVELIBC_RE_ABI_H

#include <stddef.h>
#include <stdint.h>
#include <regex.h>

#ifndef hidden
#define hidden __attribute__((__visibility__("hidden")))
#endif
#ifndef weak
#define weak __attribute__((__weak__))
#endif

/*
 * Regex ABI & Engine Dispatch Overview
 * ====================================
 * Three caller populations share <regex.h> entry points in lovelibc:
 *
 * 1. Native lovelibc & symbol-versioned ELF callers (__lovelibc_reg*):
 *    <regex.h> redirects regcomp/regexec/regfree to __lovelibc_reg*, and
 *    dynlink.c maps versioned reg*@* lookups to the same symbols. Callers
 *    allocate the full struct re_pattern_buffer (64 bytes on LP64, 32 bytes
 *    on ILP32) and pass 32-bit int regoff_t in regmatch_t. __lovelibc_regcomp
 *    stores a tre_tnfa_t * in buffer and sets used = 0.
 *
 * 2. Extended pattern-buffer callers (re_compile_pattern / re_search / re_match):
 *    Also pass a full struct re_pattern_buffer, compiled into a bytecode VM
 *    program (struct re_gnu_prog *) stored in buffer with used = RE_GNU_USED_TAG.
 *    Callers may subsequently pass that buffer to POSIX regexec() or regfree();
 *    __lovelibc_regexec and __lovelibc_regfree check used == RE_GNU_USED_TAG and
 *    delegate to __re_gnu_regexec / __re_gnu_free (weakly stubbed in regcomp.o /
 *    regexec.o so static binaries using only POSIX regex do not pull re_gnu.o).
 *
 * 3. Unversioned prebuilt musl callers (unversioned regcomp / regexec / regfree):
 *    Upstream musl defines a smaller regex_t (56 bytes on LP64 vs 64 bytes for
 *    re_pattern_buffer) with re_nsub at offset 0, and defines regoff_t as
 *    ssize_t / intptr_t (16-byte regmatch_t on LP64 vs 8 bytes here). Writing
 *    a full re_pattern_buffer into a musl caller's regex_t would overwrite 8
 *    bytes past the caller's allocation.
 *
 *    Unversioned regcomp() therefore heap-allocates an inner regex_t, populates
 *    only the 56-byte struct __musl_regex_t wrapper, stores inner in __opaque,
 *    and stamps __padding[0] = MUSL_REGEX_MAGIC. Crucially, __padding[0] sits at
 *    the exact same byte offset (16 on LP64, 8 on ILP32) as re_pattern_buffer's
 *    used field, where the three tag values (0, RE_GNU_USED_TAG, MUSL_REGEX_MAGIC)
 *    are mutually distinct. Thus unversioned regfree(&rep) or regexec(&rep, ...)
 *    called directly on an re_compile_pattern buffer safely falls through to
 *    __lovelibc_regfree / __lovelibc_regexec without misinterpreting it as a
 *    musl wrapper.
 */

/* "REGX" tag stored in re_pattern_buffer.used for re_compile_pattern buffers. */
#define RE_GNU_USED_TAG 0x52454758UL

/* "MUSL" tag stored in __musl_regex_t.__padding[0] for unversioned callers. */
#define MUSL_REGEX_MAGIC ((void *)(uintptr_t)0x4d55534cUL)

struct __musl_regex_t {
	size_t re_nsub;
	void *__opaque, *__padding[4];
	size_t __nsub2;
	char __padding2;
};

struct __musl_regmatch_t {
	intptr_t rm_so;
	intptr_t rm_eo;
};

/* Enforce ABI layout invariants across 32-bit and 64-bit targets. */
typedef char __re_abi_size_chk[
	sizeof(struct __musl_regex_t) <= sizeof(regex_t) ? 1 : -1];
typedef char __re_abi_tag_offset_chk[
	offsetof(struct __musl_regex_t, __padding[0]) ==
	offsetof(regex_t, __REPB_F(used)) ? 1 : -1];
typedef char __re_abi_tag_distinct_chk[
	(RE_GNU_USED_TAG != 0 && RE_GNU_USED_TAG != 0x4d55534cUL) ? 1 : -1];

hidden void __re_gnu_free(void *prog);
hidden int __re_gnu_regexec(const regex_t *restrict preg,
                            const char *restrict string, size_t nmatch,
                            regmatch_t pmatch[restrict], int eflags);

#endif
