#define _GNU_SOURCE
#include <fenv.h>

/*
 * On x86_64, floating-point exception masks reside in both the x87 FPU Control
 * Word (bits 0..5) and SSE MXCSR (bits 7..12), where 0 = trap enabled and
 * 1 = exception masked.
 */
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
		__asm__ __volatile__("stmxcsr %0" : "=m"(mxcsr));
		mxcsr &= ~(mask << MXCSR_EXCEPT_MASK_SHIFT);
		__asm__ __volatile__("ldmxcsr %0" : : "m"(mxcsr));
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
		__asm__ __volatile__("stmxcsr %0" : "=m"(mxcsr));
		mxcsr |= mask << MXCSR_EXCEPT_MASK_SHIFT;
		__asm__ __volatile__("ldmxcsr %0" : : "m"(mxcsr));
	}
	return (int)prev;
}

int fegetexcept(void)
{
	unsigned short cw;
	__asm__ __volatile__("fnstcw %0" : "=m"(cw));
	return (int)((~(unsigned int)cw) & FE_ALL_EXCEPT);
}
