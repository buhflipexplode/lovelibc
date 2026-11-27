#include "libc.h"
#include "locale_impl.h"

struct __libc __libc = {
	.global_locale = {
		.__ctype_b = __ctype_b_table + 128,
		.__ctype_tolower = __ctype_tolower_table + 128,
		.__ctype_toupper = __ctype_toupper_table + 128,
	},
};

size_t __hwcap;
size_t __hwcap2, __hwcap3, __hwcap4;
char *__progname=0, *__progname_full=0;

weak_alias(__progname, program_invocation_short_name);
weak_alias(__progname_full, program_invocation_name);
