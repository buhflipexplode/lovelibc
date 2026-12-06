#define _BSD_SOURCE
#include <termios.h>
#include <sys/ioctl.h>
#include <errno.h>

hidden speed_t __termios_code_to_baud(tcflag_t, speed_t);

int cfsetospeed(struct termios *tio, speed_t speed)
{
	if (speed & ~CBAUD) {
		errno = EINVAL;
		return -1;
	}
	tio->c_cflag &= ~CBAUD;
	tio->c_cflag |= speed;
	tio->__c_ospeed = __termios_code_to_baud(speed, tio->__c_ospeed);
	return 0;
}

int cfsetispeed(struct termios *tio, speed_t speed)
{
	if (speed & ~CBAUD) {
		errno = EINVAL;
		return -1;
	}
	tio->c_cflag &= ~CIBAUD;
	tio->c_cflag |= speed * (CIBAUD/CBAUD);
	tio->__c_ispeed = speed ? __termios_code_to_baud(speed, tio->__c_ispeed) : 0;
	return 0;
}
