#define _BSD_SOURCE
#include <termios.h>
#include <sys/ioctl.h>
#include <string.h>
#include <errno.h>

hidden speed_t __termios_code_to_baud(tcflag_t, speed_t);

#if !defined(__powerpc__) && !defined(__mips__) && !defined(__sh__)
#define HAVE_K_TERMIOS2 1
struct k_termios2 {
	tcflag_t c_iflag;
	tcflag_t c_oflag;
	tcflag_t c_cflag;
	tcflag_t c_lflag;
	cc_t c_line;
	cc_t c_cc[19];
	speed_t c_ispeed;
	speed_t c_ospeed;
};
#define K_TCGETS2 ((int)_IOR('T', 0x2A, struct k_termios2))
#endif

int tcgetattr(int fd, struct termios *tio)
{
#ifdef HAVE_K_TERMIOS2
	struct k_termios2 k;
	if (!ioctl(fd, K_TCGETS2, &k)) {
		tio->c_iflag = k.c_iflag;
		tio->c_oflag = k.c_oflag;
		tio->c_cflag = k.c_cflag;
		tio->c_lflag = k.c_lflag;
		tio->c_line = k.c_line;
		memcpy(tio->c_cc, k.c_cc, sizeof k.c_cc);
		if (NCCS > sizeof k.c_cc)
			memset(tio->c_cc + sizeof k.c_cc, 0, NCCS - sizeof k.c_cc);
		tio->__c_ispeed = k.c_ispeed;
		tio->__c_ospeed = k.c_ospeed;
		return 0;
	}
	if (errno != ENOTTY && errno != ENOSYS)
		return -1;
#endif
	if (ioctl(fd, TCGETS, tio))
		return -1;
#ifndef __powerpc__
	tio->__c_ospeed = __termios_code_to_baud(tio->c_cflag & CBAUD, 0);
	tcflag_t icode = (tio->c_cflag & CIBAUD) / (CIBAUD / CBAUD);
	tio->__c_ispeed = icode ? __termios_code_to_baud(icode, 0) : tio->__c_ospeed;
#endif
	return 0;
}
