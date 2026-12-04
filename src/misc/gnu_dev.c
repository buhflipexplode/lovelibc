#include <sys/sysmacros.h>

unsigned int gnu_dev_major(dev_t dev)
{
	return major(dev);
}

unsigned int gnu_dev_minor(dev_t dev)
{
	return minor(dev);
}

dev_t gnu_dev_makedev(unsigned int maj, unsigned int min)
{
	return makedev(maj, min);
}
