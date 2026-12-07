#define _GNU_SOURCE
#include <stdint.h>
#include <stdlib.h>

#define RAND48_DEFAULT_A        0x5deece66dULL
#define RAND48_DEFAULT_C        0xbU
#define RAND48_MOD_MASK         0xffffffffffffULL
#define RAND48_SEED_LOW16       0x330eU
#define IEEE754_DOUBLE_ONE_BITS 0x3ff0000000000000ULL

static uint64_t drand48_step(unsigned short int xsubi[3], struct drand48_data *buffer)
{
	if (!buffer->__init) {
		buffer->__a = RAND48_DEFAULT_A;
		buffer->__c = RAND48_DEFAULT_C;
		buffer->__init = 1;
	}

	uint64_t x = (uint64_t)xsubi[0]
		| ((uint64_t)xsubi[1] << 16)
		| ((uint64_t)xsubi[2] << 32);
	x = (x * buffer->__a + buffer->__c) & RAND48_MOD_MASK;
	xsubi[0] = (unsigned short int)x;
	xsubi[1] = (unsigned short int)(x >> 16);
	xsubi[2] = (unsigned short int)(x >> 32);
	return x;
}

int erand48_r(unsigned short int xsubi[3], struct drand48_data *restrict buffer, double *restrict result)
{
	union {
		uint64_t u;
		double f;
	} x;

	if (!xsubi || !buffer || !result)
		return -1;
	/* Place the 48-bit state into the top 48 of the 52 IEEE-754 mantissa bits of [1.0, 2.0). */
	x.u = IEEE754_DOUBLE_ONE_BITS | (drand48_step(xsubi, buffer) << 4);
	*result = x.f - 1.0;
	return 0;
}

int drand48_r(struct drand48_data *restrict buffer, double *restrict result)
{
	if (!buffer || !result)
		return -1;
	return erand48_r(buffer->__x, buffer, result);
}

int nrand48_r(unsigned short int xsubi[3], struct drand48_data *restrict buffer, long int *restrict result)
{
	if (!xsubi || !buffer || !result)
		return -1;
	*result = (long int)(drand48_step(xsubi, buffer) >> 17);
	return 0;
}

int lrand48_r(struct drand48_data *restrict buffer, long int *restrict result)
{
	if (!buffer || !result)
		return -1;
	return nrand48_r(buffer->__x, buffer, result);
}

int jrand48_r(unsigned short int xsubi[3], struct drand48_data *restrict buffer, long int *restrict result)
{
	if (!xsubi || !buffer || !result)
		return -1;
	*result = (long int)(int32_t)(drand48_step(xsubi, buffer) >> 16);
	return 0;
}

int mrand48_r(struct drand48_data *restrict buffer, long int *restrict result)
{
	if (!buffer || !result)
		return -1;
	return jrand48_r(buffer->__x, buffer, result);
}

int srand48_r(long int seedval, struct drand48_data *buffer)
{
	if (!buffer)
		return -1;
	buffer->__x[0] = RAND48_SEED_LOW16;
	buffer->__x[1] = (unsigned short int)(seedval & 0xffff);
	buffer->__x[2] = (unsigned short int)((seedval >> 16) & 0xffff);
	buffer->__a = RAND48_DEFAULT_A;
	buffer->__c = RAND48_DEFAULT_C;
	buffer->__init = 1;
	return 0;
}

int seed48_r(unsigned short int seed16v[3], struct drand48_data *buffer)
{
	if (!seed16v || !buffer)
		return -1;
	unsigned short int s0 = seed16v[0], s1 = seed16v[1], s2 = seed16v[2];
	buffer->__old_x[0] = buffer->__x[0];
	buffer->__old_x[1] = buffer->__x[1];
	buffer->__old_x[2] = buffer->__x[2];
	buffer->__x[0] = s0;
	buffer->__x[1] = s1;
	buffer->__x[2] = s2;
	buffer->__a = RAND48_DEFAULT_A;
	buffer->__c = RAND48_DEFAULT_C;
	buffer->__init = 1;
	return 0;
}

int lcong48_r(unsigned short int param[7], struct drand48_data *buffer)
{
	if (!param || !buffer)
		return -1;
	unsigned short int p0 = param[0], p1 = param[1], p2 = param[2];
	unsigned short int p3 = param[3], p4 = param[4], p5 = param[5], p6 = param[6];
	buffer->__x[0] = p0;
	buffer->__x[1] = p1;
	buffer->__x[2] = p2;
	buffer->__a = ((uint64_t)p5 << 32) | ((uint32_t)p4 << 16) | p3;
	buffer->__c = p6;
	buffer->__init = 1;
	return 0;
}
