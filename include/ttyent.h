#ifndef _TTYENT_H
#define _TTYENT_H

#ifdef __cplusplus
extern "C" {
#endif

#define _PATH_TTYS "/etc/ttys"

#define _TTYS_OFF    "off"
#define _TTYS_ON     "on"
#define _TTYS_SECURE "secure"
#define _TTYS_WINDOW "window"

#define TTY_ON      0x01
#define TTY_SECURE  0x02
#define TTY_TRUSTED 0x04
#define TTY_CONSOLE 0x08

struct ttyent {
	char *ty_name;
	char *ty_getty;
	char *ty_type;
	int ty_status;
	char *ty_window;
	char *ty_comment;
};

struct ttyent *getttyent(void);
struct ttyent *getttynam(const char *);
int setttyent(void);
int endttyent(void);

#ifdef __cplusplus
}
#endif

#endif
