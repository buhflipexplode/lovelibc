#include "libc.h"

void __monstartup(unsigned long lowpc, unsigned long highpc)
{
	(void)lowpc;
	(void)highpc;
}
weak_alias(__monstartup, monstartup);

void moncontrol(int mode)
{
	(void)mode;
}

void _mcleanup(void)
{
}
