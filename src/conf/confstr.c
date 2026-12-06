#include <unistd.h>
#include <stdio.h>
#include <errno.h>

size_t confstr(int name, char *buf, size_t len)
{
	const char *s = "";
	if (!name) {
		s = "/bin:/usr/bin";
	} else if (name == _CS_GNU_LIBC_VERSION) {
		s = "glibc 2.44";
	} else if (name == _CS_GNU_LIBPTHREAD_VERSION) {
		s = "NPTL 2.44";
	} else if ((unsigned)name > 5U &&
	           (unsigned)(name - 1000) > 7U &&
	           (unsigned)(name - 1100) > 49U) {
		errno = EINVAL;
		return 0;
	}
	// snprintf is overkill but avoid wasting code size to implement
	// this completely useless function and its truncation semantics
	return snprintf(buf, len, "%s", s) + 1;
}
