#define _ISOC2Y_SOURCE
#include <inttypes.h>

uintmax_t umaxabs(intmax_t a)
{
	return a >= 0 ? (uintmax_t)a : -(uintmax_t)a;
}
