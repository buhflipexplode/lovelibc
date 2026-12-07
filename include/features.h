#ifndef _FEATURES_H
#define _FEATURES_H

#if defined(_ALL_SOURCE) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif

#if defined(_GNU_SOURCE)
#ifndef _LARGEFILE64_SOURCE
#define _LARGEFILE64_SOURCE 1
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#ifndef _BSD_SOURCE
#define _BSD_SOURCE 1
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE 1
#endif
#endif

#if defined(_DEFAULT_SOURCE) && !defined(_BSD_SOURCE)
#define _BSD_SOURCE 1
#endif

#if !defined(_POSIX_SOURCE) && !defined(_POSIX_C_SOURCE) \
 && !defined(_XOPEN_SOURCE) && !defined(_GNU_SOURCE) \
 && !defined(_BSD_SOURCE) && !defined(__STRICT_ANSI__)
#define _BSD_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#endif

#if __STDC_VERSION__ >= 199901L
#define __restrict restrict
#elif !defined(__GNUC__)
#define __restrict
#endif

#if __STDC_VERSION__ >= 199901L || defined(__cplusplus)
#define __inline inline
#elif !defined(__GNUC__)
#define __inline
#endif

#if __STDC_VERSION__ >= 201112L
#elif defined(__GNUC__)
#define _Noreturn __attribute__((__noreturn__))
#else
#define _Noreturn
#endif

#define __REDIR(x,y) __typeof__(x) x __asm__(#y)

#if defined(_FORTIFY_SOURCE) && _FORTIFY_SOURCE > 0 && defined(__OPTIMIZE__) && __OPTIMIZE__ > 0
#if _FORTIFY_SOURCE >= 3
#define __FORTIFY_LEVEL 3
#elif _FORTIFY_SOURCE == 2
#define __FORTIFY_LEVEL 2
#else
#define __FORTIFY_LEVEL 1
#endif
#define __USE_FORTIFY_LEVEL __FORTIFY_LEVEL

#if defined(__has_builtin)
#define __fortify_has_builtin(x) __has_builtin(x)
#else
#define __fortify_has_builtin(x) 0
#endif

#if defined(__has_attribute)
#define __fortify_has_attribute(x) __has_attribute(x)
#else
#define __fortify_has_attribute(x) 0
#endif

#if __FORTIFY_LEVEL >= 3 && __fortify_has_builtin(__builtin_dynamic_object_size)
#define __bos(p) __builtin_dynamic_object_size((p), __FORTIFY_LEVEL > 1)
#define __bos0(p) __builtin_dynamic_object_size((p), 0)
#else
#define __bos(p) __builtin_object_size((p), __FORTIFY_LEVEL > 1)
#define __bos0(p) __builtin_object_size((p), 0)
#endif

/* Fortify inline dispatch:
 * - Clang lacks __builtin_va_arg_pack() and cannot evaluate __builtin_object_size
 *   on inline parameters after inlining unless annotated with __pass_object_size__
 *   (which requires __overloadable__ in C).
 * - GCC uses extern __gnu_inline__ wrappers with __builtin_va_arg_pack(). */
#ifdef __clang__
#define __fortify_inline static __inline__ __attribute__((__always_inline__, __unused__, __overloadable__))
#define __fortify_gnu_inline extern __inline__ __attribute__((__always_inline__, __gnu_inline__))
#if __FORTIFY_LEVEL >= 3 && __fortify_has_attribute(__pass_dynamic_object_size__)
#define __fortify_pos(n) __attribute__((__pass_dynamic_object_size__(n)))
#elif __fortify_has_attribute(__pass_object_size__)
#define __fortify_pos(n) __attribute__((__pass_object_size__(n)))
#else
#define __fortify_pos(n)
#endif
#define __fortify_pos0 __fortify_pos(0)
#define __fortify_pos1 __fortify_pos(__FORTIFY_LEVEL > 1)
#else
#define __fortify_inline extern __inline__ __attribute__((__always_inline__, __gnu_inline__, __artificial__))
#define __fortify_gnu_inline __fortify_inline
#define __fortify_pos0
#define __fortify_pos1
#endif
#endif

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#ifndef __attribute_const__
#if defined(__GNUC__) || defined(__clang__)
#define __attribute_const__ __attribute__((__const__))
#else
#define __attribute_const__
#endif
#endif
#endif

#if !defined(__ASSEMBLER__) && !defined(_STDC_PREDEF_H)
#include <stdc-predef.h>
#endif

#endif
