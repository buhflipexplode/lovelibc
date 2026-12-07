#define _GNU_SOURCE
#include <fenv.h>
#include <stdint.h>

/*
 * AArch64 FPCR trap-enable bits (IOE..IXE, IDE) sit 8 bits above the FPSR
 * cumulative status flags (FE_ALL_EXCEPT). Trapped FP exceptions are optional
 * in Armv8-A: cores without support treat FPCR trap-enable bits as RAZ/WI, so
 * feenableexcept reads FPCR back and returns -1 if any requested bit failed to
 * stick.
 */
#define FPCR_EXCEPT_TRAP_SHIFT 8

int feenableexcept(int excepts)
{
	uint64_t fpcr, new_fpcr, check_fpcr;
	unsigned int mask = (unsigned int)excepts & FE_ALL_EXCEPT;
	unsigned int prev;

	__asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
	prev = (unsigned int)((fpcr >> FPCR_EXCEPT_TRAP_SHIFT) & FE_ALL_EXCEPT);
	if (mask) {
		new_fpcr = fpcr | ((uint64_t)mask << FPCR_EXCEPT_TRAP_SHIFT);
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
	prev = (unsigned int)((fpcr >> FPCR_EXCEPT_TRAP_SHIFT) & FE_ALL_EXCEPT);
	if (mask) {
		new_fpcr = fpcr & ~((uint64_t)mask << FPCR_EXCEPT_TRAP_SHIFT);
		__asm__ __volatile__("msr fpcr, %0" : : "r"(new_fpcr));
	}
	return (int)prev;
}

int fegetexcept(void)
{
	uint64_t fpcr;
	__asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
	return (int)((fpcr >> FPCR_EXCEPT_TRAP_SHIFT) & FE_ALL_EXCEPT);
}
