#ifndef _STDIO_CHK_H
#define _STDIO_CHK_H

#include <stdio.h>
#include <stdarg.h>
#include <stddef.h>

hidden int __fmt_is_readonly(const void *);
hidden int __vfprintf_chk_impl(FILE *restrict, const char *restrict, va_list, int);
hidden int __vsnprintf_chk_impl(char *restrict, size_t, const char *restrict, va_list, int);
hidden int __vfwprintf_chk_impl(FILE *restrict, const wchar_t *restrict, va_list, int);
hidden int __vswprintf_chk_impl(wchar_t *restrict, size_t, const wchar_t *restrict, va_list, int);

#endif
