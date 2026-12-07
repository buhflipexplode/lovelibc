#define _BSD_SOURCE
#include <termios.h>
#include <sys/ioctl.h>
#include <string.h>
#include <errno.h>
#include "termios_impl.h"

int tcsetattr(int fd, int act, const struct termios *tio)
{
	if (act < 0 || act > 2) {
		errno = EINVAL;
		return -1;
	}
#ifdef HAVE_K_TERMIOS2
	struct k_termios2 k;
	k.c_iflag = tio->c_iflag;
	k.c_oflag = tio->c_oflag;
	k.c_cflag = tio->c_cflag;
	k.c_lflag = tio->c_lflag;
	k.c_line = tio->c_line;
	memcpy(k.c_cc, tio->c_cc, sizeof k.c_cc);
	k.c_ispeed = tio->__c_ispeed;
	k.c_ospeed = tio->__c_ospeed;
	if (!ioctl(fd, K_TCSETS2 + act, &k))
		return 0;
	if (errno != ENOTTY && errno != ENOSYS)
		return -1;
#endif
	return ioctl(fd, TCSETS+act, tio);
}
