#ifndef _TERMIOS_IMPL_H
#define _TERMIOS_IMPL_H

#include <termios.h>
#include <sys/ioctl.h>

/* Linux termios2 ioctls expose arbitrary integer baud rates in c_ispeed and
 * c_ospeed when CBAUD/CIBAUD is set to BOTHER (CBAUDEX). Architectures with
 * distinct legacy termios layouts (powerpc, mips, sh) use TCGETS/TCSETS. */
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
#define K_TCSETS2 ((int)_IOW('T', 0x2B, struct k_termios2))
#endif

hidden speed_t __termios_code_to_baud(tcflag_t, speed_t);

#endif
