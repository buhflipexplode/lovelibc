#define _GNU_SOURCE
#include <stdint.h>
#include <stdlib.h>

uint32_t arc4random_uniform(uint32_t upper_bound)
{
	uint32_t r, min;

	if (upper_bound < 2)
		return 0;

	min = -upper_bound % upper_bound;
	for (;;) {
		r = arc4random();
		if (r >= min)
			break;
	}
	return r % upper_bound;
}
