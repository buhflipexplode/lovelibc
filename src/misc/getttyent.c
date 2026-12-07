#include <stdio.h>
#include <string.h>
#include <ttyent.h>

enum {
	TTYS_LINE_CAP = 1024
};

static FILE *tf;
static char line[TTYS_LINE_CAP];
static char parsed[TTYS_LINE_CAP];
static struct ttyent tty;

static char *skip_ws(char *p)
{
	while (*p == ' ' || *p == '\t')
		p++;
	return p;
}

static char *next_tok(char **pp, char **dstp, const char *dst_end)
{
	char *p = skip_ws(*pp);
	char *start = *dstp;
	char *out = start;
	int quoted = 0;

	if (!*p || *p == '#' || out >= dst_end) {
		*pp = p;
		return 0;
	}

	while (*p) {
		char ch;
		if (quoted) {
			if (*p == '\\' && p[1]) {
				p++;
				ch = *p++;
			} else if (*p == '"') {
				quoted = 0;
				p++;
				continue;
			} else {
				ch = *p++;
			}
		} else {
			if (*p == ' ' || *p == '\t') {
				p++;
				break;
			}
			if (*p == '#')
				break;
			if (*p == '"') {
				quoted = 1;
				p++;
				continue;
			}
			ch = *p++;
		}
		if (out + 1 < dst_end)
			*out++ = ch;
	}

	*out++ = 0;
	*dstp = out;
	*pp = p;
	return start;
}

int setttyent(void)
{
	if (tf) {
		rewind(tf);
		return 1;
	}
	tf = fopen(_PATH_TTYS, "rbe");
	return tf ? 1 : 0;
}

int endttyent(void)
{
	int r = 1;
	if (tf) {
		r = fclose(tf) == 0;
		tf = 0;
	}
	return r;
}

struct ttyent *getttyent(void)
{
	if (!tf && !setttyent())
		return 0;

	const char *dst_end = parsed + sizeof parsed;

	while (fgets(line, sizeof line, tf)) {
		size_t len = strlen(line);
		if (len > 0 && line[len - 1] == '\n') {
			while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
				line[--len] = 0;
		} else if (!feof(tf)) {
			int c;
			while ((c = getc(tf)) != '\n' && c != EOF)
				;
			continue;
		} else {
			while (len > 0 && line[len - 1] == '\r')
				line[--len] = 0;
		}

		char *p = skip_ws(line);
		if (!*p || *p == '#')
			continue;

		char *dst = parsed;
		tty.ty_name = next_tok(&p, &dst, dst_end);
		if (!tty.ty_name)
			continue;
		tty.ty_getty = next_tok(&p, &dst, dst_end);
		tty.ty_type = next_tok(&p, &dst, dst_end);
		tty.ty_status = 0;
		tty.ty_window = 0;
		tty.ty_comment = 0;

		char *tok;
		while ((tok = next_tok(&p, &dst, dst_end))) {
			if (!strcmp(tok, _TTYS_ON))
				tty.ty_status |= TTY_ON;
			else if (!strcmp(tok, _TTYS_OFF))
				tty.ty_status &= ~TTY_ON;
			else if (!strcmp(tok, _TTYS_SECURE))
				tty.ty_status |= TTY_SECURE;
			else if (!strcmp(tok, "trusted"))
				tty.ty_status |= TTY_TRUSTED;
			else if (!strcmp(tok, "console"))
				tty.ty_status |= TTY_CONSOLE;
			else if (!strncmp(tok, _TTYS_WINDOW "=", sizeof _TTYS_WINDOW))
				tty.ty_window = tok + sizeof _TTYS_WINDOW;
		}

		p = skip_ws(p);
		if (*p == '#')
			tty.ty_comment = skip_ws(p + 1);

		return &tty;
	}

	return 0;
}

struct ttyent *getttynam(const char *name)
{
	struct ttyent *t;

	if (!name || !setttyent())
		return 0;

	while ((t = getttyent())) {
		if (!strcmp(name, t->ty_name))
			break;
	}
	endttyent();
	return t;
}
