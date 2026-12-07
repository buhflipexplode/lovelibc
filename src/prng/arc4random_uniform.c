#define _GNU_SOURCE
#include <stdint.h>
#include <stdlib.h>

/*
 * Return a uniformly distributed integer in [0, upper_bound) without modulo
 * bias by rejecting draws below (2^32 mod upper_bound).
 */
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
