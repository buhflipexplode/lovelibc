#ifndef	_SYS_XATTR_H
#define	_SYS_XATTR_H
#ifdef __cplusplus
extern "C" {
#endif

#define __NEED_ssize_t
#define __NEED_size_t
#include <bits/alltypes.h>

/* Coordinate XATTR_* flags with <linux/xattr.h> / <linux/libc-compat.h> in
 * either inclusion order. */
#if (!defined(_LINUX_XATTR_H) && !defined(_UAPI_LINUX_XATTR_H) && !defined(__USE_KERNEL_XATTR_DEFS)) \
 || (defined(__UAPI_DEF_XATTR) && !__UAPI_DEF_XATTR)
#define XATTR_CREATE 1
#define XATTR_REPLACE 2
#undef __UAPI_DEF_XATTR
#define __UAPI_DEF_XATTR        0
#endif

ssize_t getxattr(const char *, const char *, void *, size_t);
ssize_t lgetxattr(const char *, const char *, void *, size_t);
ssize_t fgetxattr(int, const char *, void *, size_t);
ssize_t listxattr(const char *, char *, size_t);
ssize_t llistxattr(const char *, char *, size_t);
ssize_t flistxattr(int, char *, size_t);
int setxattr(const char *, const char *, const void *, size_t, int);
int lsetxattr(const char *, const char *, const void *, size_t, int);
int fsetxattr(int, const char *, const void *, size_t, int);
int removexattr(const char *, const char *);
int lremovexattr(const char *, const char *);
int fremovexattr(int, const char *);

#ifdef __cplusplus
}
#endif
#endif
