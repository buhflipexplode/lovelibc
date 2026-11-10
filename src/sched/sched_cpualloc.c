#define _GNU_SOURCE
#include <sched.h>
#include <stdlib.h>
#include <errno.h>

cpu_set_t *__sched_cpualloc(size_t count)
{
	size_t bits = 8 * sizeof(unsigned long);
	size_t words = count / bits + (count % bits != 0);
	if (words > (size_t)-1 / sizeof(unsigned long)) {
		errno = ENOMEM;
		return 0;
	}
	return calloc(words, sizeof(unsigned long));
}

void __sched_cpufree(cpu_set_t *set)
{
	free(set);
}
