#define _GNU_SOURCE
#undef _FORTIFY_SOURCE
#include "stdio_impl.h"
#include "stdio_chk.h"

int __vdprintf_chk(int fd, int flag, const char *restrict format, va_list ap)
{
	FILE f = {
		.fd = fd, .lbf = EOF, .write = __stdio_write,
		.buf = (void *)format, .buf_size = 0,
		.lock = -1
	};
	return __vfprintf_chk_impl(&f, format, ap, flag);
}
