#define _GNU_SOURCE
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "nss_impl.h"
#include "stdio_impl.h"

static int ieq_lit(const char *s, size_t n, const char *lit)
{
	size_t i;
	for (i = 0; i < n; i++) {
		if (!lit[i] || tolower((unsigned char)s[i]) != tolower((unsigned char)lit[i]))
			return 0;
	}
	return lit[n] == '\0';
}

static const char *parse_actions(const char *p, int act[4])
{
	act[NSS_DB_SUCCESS] = NSS_DB_ACT_RETURN;
	act[NSS_DB_NOTFOUND] = NSS_DB_ACT_CONTINUE;
	act[NSS_DB_UNAVAIL] = NSS_DB_ACT_CONTINUE;
	act[NSS_DB_TRYAGAIN] = NSS_DB_ACT_CONTINUE;

	while (*p == ' ' || *p == '\t') p++;
	while (*p == '[') {
		p++;
		while (*p && *p != ']') {
			int neg = 0, st = -1, a = -1;
			const char *ss, *as;
			size_t sl, al;
			while (*p == ' ' || *p == '\t') p++;
			if (!*p || *p == ']') break;
			if (*p == '!') {
				neg = 1;
				p++;
			}
			ss = p;
			while (*p && *p != '=' && *p != ' ' && *p != '\t' && *p != ']') p++;
			sl = (size_t)(p - ss);
			while (*p == ' ' || *p == '\t') p++;
			if (*p != '=') {
				while (*p && *p != ' ' && *p != '\t' && *p != ']') p++;
				continue;
			}
			p++;
			while (*p == ' ' || *p == '\t') p++;
			as = p;
			while (*p && *p != ' ' && *p != '\t' && *p != ']') p++;
			al = (size_t)(p - as);

			if (ieq_lit(ss, sl, "success")) st = NSS_DB_SUCCESS;
			else if (ieq_lit(ss, sl, "notfound")) st = NSS_DB_NOTFOUND;
			else if (ieq_lit(ss, sl, "unavail")) st = NSS_DB_UNAVAIL;
			else if (ieq_lit(ss, sl, "tryagain")) st = NSS_DB_TRYAGAIN;

			if (ieq_lit(as, al, "return")) a = NSS_DB_ACT_RETURN;
			else if (ieq_lit(as, al, "continue")) a = NSS_DB_ACT_CONTINUE;
			else if (ieq_lit(as, al, "merge")) a = NSS_DB_ACT_MERGE;

			if (st >= 0 && a >= 0) {
				if (neg) {
					int i;
					for (i = 0; i < 4; i++)
						if (i != st) act[i] = a;
				} else {
					act[st] = a;
				}
			}
		}
		if (*p == ']') p++;
		while (*p == ' ' || *p == '\t') p++;
	}
	return p;
}

static void walk_line(const char *p, nss_svc_cb cb, void *ctx)
{
	int act[4];
	while (*p) {
		const char *svc;
		size_t len;
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
		if (!*p) break;
		svc = p;
		while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != '[') p++;
		len = (size_t)(p - svc);
		if (!len) {
			p = parse_actions(p, act);
			continue;
		}
		p = parse_actions(p, act);
		if (cb(svc, len, act, ctx))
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
			char *p, *c;
			if (l == sizeof line - 1 && line[l - 1] != '\n') {
				int ch;
				while ((ch = getc(f)) != EOF && ch != '\n');
			}
			c = strchr(line, '#');
			if (c) *c = 0;
			p = line;
			while (*p == ' ' || *p == '\t') p++;
			if (strncmp(p, db, dblen) != 0) continue;
			p += dblen;
			while (*p == ' ' || *p == '\t') p++;
			if (*p != ':') continue;
			p++;
			found = 1;
			walk_line(p, cb, ctx);
			break;
		}
		__fclose_ca(f);
	}

	if (!found && def_line)
		walk_line(def_line, cb, ctx);

	return found;
}
