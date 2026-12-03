#include <features.h>

#undef assert

#if (defined(__cplusplus) && __cplusplus > 202302L) \
 || (!defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L \
     && (defined(_ISOC23_SOURCE) || defined(_ISOC2X_SOURCE) || __STDC_VERSION__ >= 202311L))
#ifdef NDEBUG
#define assert(...) ((void)0)
#elif defined(__cplusplus)
#define assert(...) ((void)((true ? (void)0 : (void)bool(__VA_ARGS__)), ((__VA_ARGS__) || (__assert_fail(#__VA_ARGS__, __FILE__, __LINE__, __func__), 0))))
#else
#define assert(...) ((void)sizeof(__assert_arg_check(__VA_ARGS__)), ((void)((__VA_ARGS__) || (__assert_fail(#__VA_ARGS__, __FILE__, __LINE__, __func__), 0))))
#endif
#else
#ifdef NDEBUG
#define assert(x) (void)0
#else
#define assert(x) ((void)((x) || (__assert_fail(#x, __FILE__, __LINE__, __func__),0)))
#endif
#endif

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define static_assert _Static_assert
#endif

#ifdef __cplusplus
extern "C" {
#endif

_Noreturn void __assert_fail (const char *, const char *, int, const char *);
#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L \
 && (defined(_ISOC23_SOURCE) || defined(_ISOC2X_SOURCE) || __STDC_VERSION__ >= 202311L)
int __assert_arg_check (_Bool);
#endif

#ifdef __cplusplus
}
#endif
