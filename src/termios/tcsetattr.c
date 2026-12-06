#define _BSD_SOURCE
#include <termios.h>
#include <sys/ioctl.h>
#include <string.h>
#include <errno.h>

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
#define K_TCSETS2 ((int)_IOW('T', 0x2B, struct k_termios2))
#endif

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
