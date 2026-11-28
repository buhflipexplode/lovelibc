#define _GNU_SOURCE
#include <fenv.h>
#include "libc.h"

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
		if (__hwcap & 0x02000000U) {
			__asm__ __volatile__("stmxcsr %0" : "=m"(mxcsr));
			mxcsr &= ~(mask << 7);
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
		if (__hwcap & 0x02000000U) {
			__asm__ __volatile__("stmxcsr %0" : "=m"(mxcsr));
			mxcsr |= (mask << 7);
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
