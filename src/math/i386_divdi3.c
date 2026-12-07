#if defined(__i386__)

#include <stdint.h>

/*
 * 64-bit integer division/modulo runtime helpers for 32-bit x86 (i386),
 * allowing libc.so (-nostdlib) to perform uint64_t/int64_t division without
 * unresolved libgcc symbol dependencies or GOT/TLS relocations.
 */
static uint64_t udivmod64(uint64_t n, uint64_t d, uint64_t *rem)
{
	uint64_t q = 0, r = 0;
	int i;

	if (d == 0) {
		volatile unsigned z = 0;
		return 1U / z;
	}

	if ((uint32_t)(n >> 32) == 0 && (uint32_t)(d >> 32) == 0) {
		uint32_t n32 = (uint32_t)n;
		uint32_t d32 = (uint32_t)d;
		if (rem) *rem = n32 % d32;
		return n32 / d32;
	}

	for (i = 63; i >= 0; i--) {
		uint64_t carry = r >> 63;
		r = (r << 1) | ((n >> i) & 1ULL);
		if (carry || r >= d) {
			r -= d;
			q |= (1ULL << i);
		}
	}

	if (rem) *rem = r;
	return q;
}

uint64_t __udivdi3(uint64_t n, uint64_t d)
{
	return udivmod64(n, d, 0);
}

uint64_t __umoddi3(uint64_t n, uint64_t d)
{
	uint64_t r;
	udivmod64(n, d, &r);
	return r;
}

int64_t __divdi3(int64_t a, int64_t b)
{
	uint64_t ua = a < 0 ? 0ULL - (uint64_t)a : (uint64_t)a;
	uint64_t ub = b < 0 ? 0ULL - (uint64_t)b : (uint64_t)b;
	uint64_t q = udivmod64(ua, ub, 0);
	return ((a < 0) != (b < 0)) ? (int64_t)(0ULL - q) : (int64_t)q;
}

int64_t __moddi3(int64_t a, int64_t b)
{
	uint64_t ua = a < 0 ? 0ULL - (uint64_t)a : (uint64_t)a;
	uint64_t ub = b < 0 ? 0ULL - (uint64_t)b : (uint64_t)b;
	uint64_t r;
	udivmod64(ua, ub, &r);
	return a < 0 ? (int64_t)(0ULL - r) : (int64_t)r;
}

#endif
