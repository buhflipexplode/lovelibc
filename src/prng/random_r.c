#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>

/*
 * Reentrant nonlinear additive-feedback PRNG (random_r / initstate_r /
 * setstate_r). TYPE_0 is a 32-bit LCG; TYPE_1..TYPE_4 use trinomial feedback
 * polynomials x^deg + x^sep + 1 over a circular int32_t table.
 *
 * State buffers reserve word 0 (state[-1]) to pack the rear-pointer index and
 * generator type as (rptr - state) * MAX_TYPES + rand_type so setstate_r() can
 * later restore a suspended state array.
 */

enum {
	TYPE_0    = 0,
	TYPE_1    = 1,
	TYPE_2    = 2,
	TYPE_3    = 3,
	TYPE_4    = 4,
	MAX_TYPES = 5
};

#define TYPE0_LCG_MULT  1103515245U
#define TYPE0_LCG_INCR  12345U
#define PARK_MILLER_A   16807LL
#define PARK_MILLER_MOD 2147483647LL

static const int rand_deg_tab[MAX_TYPES] = { 0, 7, 15, 31, 63 };
static const int rand_sep_tab[MAX_TYPES] = { 0, 3, 1, 3, 1 };

static int save_state(struct random_data *buf)
{
	int type = buf->rand_type;

	if (!buf->state)
		return 1;
	if (type < 0 || type >= MAX_TYPES)
		return 0;
	if (type == TYPE_0) {
		buf->state[-1] = 0;
	} else {
		if (!buf->rptr || buf->rptr < buf->state || buf->rptr >= buf->end_ptr)
			return 0;
		buf->state[-1] = (int32_t)((buf->rptr - buf->state) * MAX_TYPES + type);
	}
	return 1;
}

int random_r(struct random_data *restrict buf, int32_t *restrict result)
{
	if (!buf || !result || !buf->state || buf->rand_type < 0 || buf->rand_type >= MAX_TYPES) {
		errno = EINVAL;
		return -1;
	}

	int32_t *state = buf->state;
	if (buf->rand_type == TYPE_0) {
		uint32_t val = ((uint32_t)state[0] * TYPE0_LCG_MULT + TYPE0_LCG_INCR) & 0x7fffffffU;
		state[0] = (int32_t)val;
		*result = (int32_t)val;
	} else {
		int32_t *fptr = buf->fptr;
		int32_t *rptr = buf->rptr;
		int32_t *end_ptr = buf->end_ptr;

		if (!fptr || !rptr || end_ptr <= state) {
			errno = EINVAL;
			return -1;
		}
		uint32_t val = (uint32_t)*fptr + (uint32_t)*rptr;
		*fptr = (int32_t)val;
		*result = (int32_t)(val >> 1);
		if (++fptr >= end_ptr)
			fptr = state;
		if (++rptr >= end_ptr)
			rptr = state;
		buf->fptr = fptr;
		buf->rptr = rptr;
	}
	return 0;
}

int srandom_r(unsigned int seed, struct random_data *buf)
{
	if (!buf || buf->rand_type < 0 || buf->rand_type >= MAX_TYPES || !buf->state) {
		errno = EINVAL;
		return -1;
	}

	int type = buf->rand_type;
	int32_t *state = buf->state;
	int32_t word = (int32_t)(seed ? seed : 1U);

	if (type == TYPE_0) {
		state[0] = word;
		return 0;
	}

	int deg = rand_deg_tab[type];
	state[0] = word;
	for (int i = 1; i < deg; i++) {
		int64_t next = (PARK_MILLER_A * (int64_t)word) % PARK_MILLER_MOD;
		if (next < 0)
			next += PARK_MILLER_MOD;
		word = (int32_t)next;
		state[i] = word;
	}

	buf->fptr = &state[buf->rand_sep];
	buf->rptr = &state[0];
	for (int i = 0; i < 10 * deg; i++) {
		int32_t dummy;
		if (random_r(buf, &dummy) < 0)
			return -1;
	}
	return 0;
}

int initstate_r(unsigned int seed, char *restrict statebuf, size_t statelen, struct random_data *restrict buf)
{
	int type;

	if (!buf || !statebuf || statelen < 8) {
		errno = EINVAL;
		return -1;
	}

	save_state(buf);

	if (statelen < 32)       type = TYPE_0;
	else if (statelen < 64)  type = TYPE_1;
	else if (statelen < 128) type = TYPE_2;
	else if (statelen < 256) type = TYPE_3;
	else                     type = TYPE_4;

	int deg = rand_deg_tab[type];
	int sep = rand_sep_tab[type];

	buf->rand_type = type;
	buf->rand_deg = deg;
	buf->rand_sep = sep;
	buf->state = &((int32_t *)statebuf)[1];
	buf->end_ptr = &buf->state[deg];

	if (srandom_r(seed, buf) < 0)
		return -1;

	buf->state[-1] = (type == TYPE_0)
		? 0
		: (int32_t)((buf->rptr - buf->state) * MAX_TYPES + type);
	return 0;
}

int setstate_r(char *restrict statebuf, struct random_data *restrict buf)
{
	if (!statebuf || !buf) {
		errno = EINVAL;
		return -1;
	}

	int32_t *new_state = &((int32_t *)statebuf)[1];
	if (new_state == buf->state && !save_state(buf)) {
		errno = EINVAL;
		return -1;
	}

	int32_t header = ((int32_t *)statebuf)[0];
	if (header < 0) {
		errno = EINVAL;
		return -1;
	}
	int type = header % MAX_TYPES;
	int deg = rand_deg_tab[type];
	int sep = rand_sep_tab[type];
	int rear = header / MAX_TYPES;
	if (type == TYPE_0 ? rear != 0 : (unsigned)rear >= (unsigned)deg) {
		errno = EINVAL;
		return -1;
	}

	if (new_state != buf->state)
		save_state(buf);

	buf->rand_type = type;
	buf->rand_deg = deg;
	buf->rand_sep = sep;
	buf->state = new_state;
	buf->end_ptr = &new_state[deg];
	if (type == TYPE_0) {
		buf->rptr = new_state;
		buf->fptr = new_state;
	} else {
		buf->rptr = &new_state[rear];
		buf->fptr = &new_state[(rear + sep) % deg];
	}
	return 0;
}
