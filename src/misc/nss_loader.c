#define _GNU_SOURCE
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "nss_impl.h"
#include "stdio_impl.h"

enum {
	NSS_STATUS_COUNT = 4
};

static const char *skip_hspace(const char *p)
{
	while (*p == ' ' || *p == '\t')
		p++;
	return p;
}

static int ieq_lit(const char *s, size_t n, const char *lit)
{
	for (size_t i = 0; i < n; i++) {
		if (!lit[i] || tolower((unsigned char)s[i]) != tolower((unsigned char)lit[i]))
			return 0;
	}
	return lit[n] == '\0';
}

/*
 * Parse optional "[!STATUS=ACTION ...]" reaction clauses following an
 * /etc/nsswitch.conf service token.
 */
static const char *parse_actions(const char *p, int act[NSS_STATUS_COUNT])
{
	act[NSS_DB_SUCCESS]  = NSS_DB_ACT_RETURN;
	act[NSS_DB_NOTFOUND] = NSS_DB_ACT_CONTINUE;
	act[NSS_DB_UNAVAIL]  = NSS_DB_ACT_CONTINUE;
	act[NSS_DB_TRYAGAIN] = NSS_DB_ACT_CONTINUE;

	p = skip_hspace(p);
	while (*p == '[') {
		p++;
		while (*p && *p != ']') {
			int neg = 0, st = -1, a = -1;
			p = skip_hspace(p);
			if (!*p || *p == ']')
				break;
			if (*p == '!') {
				neg = 1;
				p++;
			}
			const char *ss = p;
			while (*p && *p != '=' && *p != ' ' && *p != '\t' && *p != ']')
				p++;
			size_t sl = (size_t)(p - ss);
			p = skip_hspace(p);
			if (*p != '=') {
				while (*p && *p != ' ' && *p != '\t' && *p != ']')
					p++;
				continue;
			}
			p = skip_hspace(p + 1);
			const char *as = p;
			while (*p && *p != ' ' && *p != '\t' && *p != ']')
				p++;
			size_t al = (size_t)(p - as);

			if (ieq_lit(ss, sl, "success"))       st = NSS_DB_SUCCESS;
			else if (ieq_lit(ss, sl, "notfound")) st = NSS_DB_NOTFOUND;
			else if (ieq_lit(ss, sl, "unavail"))  st = NSS_DB_UNAVAIL;
			else if (ieq_lit(ss, sl, "tryagain")) st = NSS_DB_TRYAGAIN;

			if (ieq_lit(as, al, "return"))        a = NSS_DB_ACT_RETURN;
			else if (ieq_lit(as, al, "continue")) a = NSS_DB_ACT_CONTINUE;
			else if (ieq_lit(as, al, "merge"))    a = NSS_DB_ACT_MERGE;

			if (st >= 0 && a >= 0) {
				if (neg) {
					for (int i = 0; i < NSS_STATUS_COUNT; i++) {
						if (i != st)
							act[i] = a;
					}
				} else {
					act[st] = a;
				}
			}
		}
		if (*p == ']')
			p++;
		p = skip_hspace(p);
	}
	return p;
}

static void walk_line(const char *p, nss_svc_cb cb, void *ctx)
{
	int act[NSS_STATUS_COUNT];
	while (*p) {
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
			p++;
		if (!*p)
			break;
		const char *svc = p;
		while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != '[')
			p++;
		size_t len = (size_t)(p - svc);
		p = parse_actions(p, act);
		if (len && cb(svc, len, act, ctx))
			break;
	}
}

int __nss_walk_db(const char *db, const char *def_line, nss_svc_cb cb, void *ctx)
{
	unsigned char _buf[1024];
	FILE _f, *f;
	char line[1024];
	size_t dblen = strlen(db);
	int found = 0;

	f = __fopen_rb_ca("/etc/nsswitch.conf", &_f, _buf, sizeof _buf);
	if (f) {
		while (fgets(line, sizeof line, f)) {
			size_t l = strlen(line);
			if (l == sizeof line - 1 && line[l - 1] != '\n') {
				int ch;
				while ((ch = getc(f)) != EOF && ch != '\n')
					;
			}
			char *c = strchr(line, '#');
			if (c)
				*c = 0;
			const char *p = skip_hspace(line);
			if (strncmp(p, db, dblen) != 0)
				continue;
			p = skip_hspace(p + dblen);
			if (*p != ':')
				continue;
			found = 1;
			walk_line(p + 1, cb, ctx);
			break;
		}
		__fclose_ca(f);
	}

	if (!found && def_line)
		walk_line(def_line, cb, ctx);

	return found;
}
