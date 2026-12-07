#define _GNU_SOURCE
#include <termios.h>
#include <stddef.h>
#include "termios_impl.h"

/* Non-standard integer baud rates use BOTHER (CBAUDEX on most Linux ABIs,
 * or 0000037 on architectures where CBAUDEX aliases B57600). */
#if CBAUDEX != B57600
#define TERMIOS_BOTHER CBAUDEX
#else
#define TERMIOS_BOTHER 0000037
#endif

static const struct {
	tcflag_t code;
	baud_t baud;
} baud_table[] = {
	{ B0,       0 },
	{ B50,      50 },
	{ B75,      75 },
	{ B110,     110 },
	{ B134,     134 },
	{ B150,     150 },
	{ B200,     200 },
	{ B300,     300 },
	{ B600,     600 },
	{ B1200,    1200 },
	{ B1800,    1800 },
	{ B2400,    2400 },
	{ B4800,    4800 },
	{ B9600,    9600 },
	{ B19200,   19200 },
	{ B38400,   38400 },
	{ B57600,   57600 },
	{ B115200,  115200 },
	{ B230400,  230400 },
	{ B460800,  460800 },
	{ B500000,  500000 },
	{ B576000,  576000 },
	{ B921600,  921600 },
	{ B1000000, 1000000 },
	{ B1152000, 1152000 },
	{ B1500000, 1500000 },
	{ B2000000, 2000000 },
	{ B2500000, 2500000 },
	{ B3000000, 3000000 },
	{ B3500000, 3500000 },
	{ B4000000, 4000000 },
};

static tcflag_t baud_to_code(baud_t baud)
{
	for (size_t i = 0; i < sizeof baud_table / sizeof *baud_table; i++) {
		if (baud_table[i].baud == baud)
			return baud_table[i].code;
	}
	return TERMIOS_BOTHER;
}

hidden baud_t __termios_code_to_baud(tcflag_t code, baud_t fallback)
{
	if (code == TERMIOS_BOTHER)
		return fallback;
	for (size_t i = 0; i < sizeof baud_table / sizeof *baud_table; i++) {
		if (baud_table[i].code == code)
			return baud_table[i].baud;
	}
	return fallback;
}

baud_t cfgetobaud(const struct termios *tio)
{
	return __termios_code_to_baud(tio->c_cflag & CBAUD, tio->__c_ospeed);
}

baud_t cfgetibaud(const struct termios *tio)
{
	tcflag_t code = (tio->c_cflag & CIBAUD) / (CIBAUD / CBAUD);
	if (!code)
		return tio->__c_ispeed;
	return __termios_code_to_baud(code, tio->__c_ispeed);
}

int cfsetobaud(struct termios *tio, baud_t baud)
{
	tcflag_t code = baud_to_code(baud);
	tio->c_cflag = (tio->c_cflag & ~CBAUD) | code;
	tio->__c_ospeed = baud;
	if (!(tio->c_cflag & CIBAUD) && tio->__c_ispeed)
		tio->__c_ispeed = baud;
	return 0;
}

int cfsetibaud(struct termios *tio, baud_t baud)
{
	if (baud == 0) {
		tio->c_cflag &= ~CIBAUD;
		tio->__c_ispeed = 0;
		return 0;
	}
	tcflag_t code = baud_to_code(baud);
	tio->c_cflag = (tio->c_cflag & ~CIBAUD) | (code * (CIBAUD / CBAUD));
	tio->__c_ispeed = baud;
	return 0;
}

int cfsetbaud(struct termios *tio, baud_t baud)
{
	int r = cfsetobaud(tio, baud);
	if (!r) r = cfsetibaud(tio, baud);
	return r;
}
