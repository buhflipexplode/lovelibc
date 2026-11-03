#ifndef _ARGZ_H
#define _ARGZ_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>
#include <errno.h>

#define __NEED_size_t
#include <bits/alltypes.h>

#ifndef __error_t_defined
typedef int error_t;
#define __error_t_defined 1
#endif

error_t argz_create(char *const [], char **__restrict, size_t *__restrict);
error_t argz_create_sep(const char *__restrict, int, char **__restrict, size_t *__restrict);
size_t argz_count(const char *, size_t);
void argz_extract(const char *__restrict, size_t, char **__restrict);
void argz_stringify(char *, size_t, int);
error_t argz_append(char **__restrict, size_t *__restrict, const char *__restrict, size_t);
error_t argz_add(char **__restrict, size_t *__restrict, const char *__restrict);
error_t argz_add_sep(char **__restrict, size_t *__restrict, const char *__restrict, int);
void argz_delete(char **__restrict, size_t *__restrict, char *__restrict);
error_t argz_insert(char **__restrict, size_t *__restrict, char *__restrict, const char *__restrict);
error_t argz_replace(char **__restrict, size_t *__restrict, const char *__restrict, const char *__restrict, unsigned int *__restrict);
char *argz_next(const char *__restrict, size_t, const char *__restrict);

error_t __argz_create(char *const [], char **__restrict, size_t *__restrict);
error_t __argz_create_sep(const char *__restrict, int, char **__restrict, size_t *__restrict);
size_t __argz_count(const char *, size_t);
void __argz_extract(const char *__restrict, size_t, char **__restrict);
void __argz_stringify(char *, size_t, int);
error_t __argz_append(char **__restrict, size_t *__restrict, const char *__restrict, size_t);
error_t __argz_add(char **__restrict, size_t *__restrict, const char *__restrict);
error_t __argz_add_sep(char **__restrict, size_t *__restrict, const char *__restrict, int);
error_t __argz_insert(char **__restrict, size_t *__restrict, char *__restrict, const char *__restrict);
error_t __argz_replace(char **__restrict, size_t *__restrict, const char *__restrict, const char *__restrict, unsigned int *__restrict);
char *__argz_next(const char *__restrict, size_t, const char *__restrict);

#ifdef __cplusplus
}
#endif

#endif
