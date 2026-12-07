#define _GNU_SOURCE
#include <fenv.h>
#include "libc.h"

/*
 * x87 FCW masks exceptions in bits 0..5 (0 = trap unmasked, 1 = masked).
 * When SSE is present (AT_HWCAP CPUID EDX bit 25), mirror the mask into MXCSR
 * bits 7..12 so scalar/vector SSE instructions honor the same trap mask.
 */
#define HWCAP_I386_SSE          (1U << 25)
#define MXCSR_EXCEPT_MASK_SHIFT 7

int feenableexcept(int excepts)
{
	unsigned short cw;
	unsigned int mxcsr;
	unsigned int mask = (unsigned int)excepts & FE_ALL_EXCEPT;
	unsigned int prev;

	__asm__ __volatile__("fnstcw %0" : "=m"(cw));
	prev = (~(unsigned int)cw) & FE_ALL_EXCEPT;
	if (mask) {
		cw &= (unsigned short)~mask;
		__asm__ __volatile__("fldcw %0" : : "m"(cw));
		if (__hwcap & HWCAP_I386_SSE) {
			__asm__ __volatile__("stmxcsr %0" : "=m"(mxcsr));
			mxcsr &= ~(mask << MXCSR_EXCEPT_MASK_SHIFT);
			__asm__ __volatile__("ldmxcsr %0" : : "m"(mxcsr));
		}
	}
	return (int)prev;
}

int fedisableexcept(int excepts)
{
	unsigned short cw;
	unsigned int mxcsr;
	unsigned int mask = (unsigned int)excepts & FE_ALL_EXCEPT;
	unsigned int prev;

	__asm__ __volatile__("fnstcw %0" : "=m"(cw));
	prev = (~(unsigned int)cw) & FE_ALL_EXCEPT;
	if (mask) {
		cw |= (unsigned short)mask;
		__asm__ __volatile__("fldcw %0" : : "m"(cw));
		if (__hwcap & HWCAP_I386_SSE) {
			__asm__ __volatile__("stmxcsr %0" : "=m"(mxcsr));
			mxcsr |= mask << MXCSR_EXCEPT_MASK_SHIFT;
			__asm__ __volatile__("ldmxcsr %0" : : "m"(mxcsr));
		}
	}
	return (int)prev;
}

int fegetexcept(void)
{
	unsigned short cw;
	__asm__ __volatile__("fnstcw %0" : "=m"(cw));
	return (int)((~(unsigned int)cw) & FE_ALL_EXCEPT);
}
