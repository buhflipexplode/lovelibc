#ifndef _SYS_CDEFS_H
#define _SYS_CDEFS_H

/* Legacy BSD/SysV source-compatibility macros. Attribute macros are guarded
 * individually with #ifndef so <linux/compiler*.h> can be included before or
 * after <sys/cdefs.h> without macro-redefinition warnings. */
#ifdef __cplusplus
#define __BEGIN_DECLS extern "C" {
#define __END_DECLS }
#else
#define __BEGIN_DECLS
#define __END_DECLS
#endif

#define __P(args) args
#define __PMT(args) args
#define __CONCAT(x,y) x ## y
#define __STRING(x) #x

#if !defined(__cplusplus) && (defined(__GNUC__) || defined(__clang__))
#define __THROW __attribute__((__nothrow__))
#define __THROWNL __attribute__((__nothrow__))
#define __NTH(fct) fct __THROW
#else
#define __THROW
#define __THROWNL
#define __NTH(fct) fct
#endif

#if defined(__GNUC__) || defined(__clang__)
#ifndef __attribute_const__
#define __attribute_const__ __attribute__((__const__))
#endif
#ifndef __attribute_pure__
#define __attribute_pure__ __attribute__((__pure__))
#endif
#ifndef __attribute_malloc__
#define __attribute_malloc__ __attribute__((__malloc__))
#endif
#ifndef __attribute_used__
#define __attribute_used__ __attribute__((__used__))
#endif
#ifndef __attribute_noinline__
#define __attribute_noinline__ __attribute__((__noinline__))
#endif
#ifndef __attribute_deprecated__
#define __attribute_deprecated__ __attribute__((__deprecated__))
#endif
#ifndef __attribute_warn_unused_result__
#define __attribute_warn_unused_result__ __attribute__((__warn_unused_result__))
#endif
#ifndef __always_inline
#define __always_inline __inline __attribute__((__always_inline__))
#endif
#ifndef __nonnull
#define __nonnull(params) __attribute__((__nonnull__ params))
#endif
#ifndef __predict_true
#define __predict_true(exp) __builtin_expect(!!(exp), 1)
#endif
#ifndef __predict_false
#define __predict_false(exp) __builtin_expect(!!(exp), 0)
#endif
#else
#ifndef __attribute_const__
#define __attribute_const__
#endif
#ifndef __attribute_pure__
#define __attribute_pure__
#endif
#ifndef __attribute_malloc__
#define __attribute_malloc__
#endif
#ifndef __attribute_used__
#define __attribute_used__
#endif
#ifndef __attribute_noinline__
#define __attribute_noinline__
#endif
#ifndef __attribute_deprecated__
#define __attribute_deprecated__
#endif
#ifndef __attribute_warn_unused_result__
#define __attribute_warn_unused_result__
#endif
#ifndef __always_inline
#define __always_inline inline
#endif
#ifndef __nonnull
#define __nonnull(params)
#endif
#ifndef __predict_true
#define __predict_true(exp) (exp)
#endif
#ifndef __predict_false
#define __predict_false(exp) (exp)
#endif
#endif

#ifndef __wur
#define __wur __attribute_warn_unused_result__
#endif

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L && !defined(__cplusplus)
#define __restrict_arr restrict
#define __flexarr []
#else
#define __restrict_arr
#if defined(__GNUC__) || defined(__clang__)
#define __flexarr []
#else
#define __flexarr [1]
#endif
#endif

#endif
