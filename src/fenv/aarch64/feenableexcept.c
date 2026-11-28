#define _GNU_SOURCE
#include <fenv.h>
#include <stdint.h>

#define FE_EXCEPT_SHIFT 8

int feenableexcept(int excepts)
{
	uint64_t fpcr, new_fpcr, check_fpcr;
	unsigned int mask = (unsigned int)excepts & FE_ALL_EXCEPT;
	unsigned int prev;

	__asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
	prev = (unsigned int)((fpcr >> FE_EXCEPT_SHIFT) & FE_ALL_EXCEPT);
	if (mask) {
		new_fpcr = fpcr | ((uint64_t)mask << FE_EXCEPT_SHIFT);
		__asm__ __volatile__("msr fpcr, %0" : : "r"(new_fpcr));
		__asm__ __volatile__("mrs %0, fpcr" : "=r"(check_fpcr));
		if ((new_fpcr & ~check_fpcr) != 0) {
			__asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
			return -1;
		}
	}
	return (int)prev;
}

int fedisableexcept(int excepts)
{
	uint64_t fpcr, new_fpcr;
	unsigned int mask = (unsigned int)excepts & FE_ALL_EXCEPT;
	unsigned int prev;

	__asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
	prev = (unsigned int)((fpcr >> FE_EXCEPT_SHIFT) & FE_ALL_EXCEPT);
	if (mask) {
		new_fpcr = fpcr & ~((uint64_t)mask << FE_EXCEPT_SHIFT);
		__asm__ __volatile__("msr fpcr, %0" : : "r"(new_fpcr));
	}
	return (int)prev;
}

int fegetexcept(void)
{
	uint64_t fpcr;
	__asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
	return (int)((fpcr >> FE_EXCEPT_SHIFT) & FE_ALL_EXCEPT);
}
