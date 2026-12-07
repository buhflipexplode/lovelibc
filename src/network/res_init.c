#define _BSD_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <resolv.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "libc.h"
#include "lookup.h"
#include "stdio_impl.h"
#include "syscall.h"

#define DNS_PORT 53

struct res_flag_opt {
	const char *name;
	uint8_t len;
	unsigned long flag;
};

static const struct res_flag_opt res_flag_opts[] = {
	{ "debug",                 5,  RES_DEBUG       },
	{ "use-vc",                6,  RES_USEVC       },
	{ "usevc",                 5,  RES_USEVC       },
	{ "rotate",                6,  RES_ROTATE      },
	{ "edns0",                 5,  RES_USE_EDNS0   },
	{ "no-tld-query",          12, RES_NOTLDQUERY  },
	{ "trust-ad",              8,  RES_TRUSTAD     },
	{ "no-aaaa",               7,  RES_NOAAAA      },
	{ "single-request",        14, RES_SNGLKUP     },
	{ "single-request-reopen", 21, RES_SNGLKUPREOP },
};

static void apply_res_options(res_state statp, const char *p)
{
	while (*p) {
		while (*p && isspace((unsigned char)*p))
			p++;
		if (!*p)
			break;
		const char *end = p;
		while (*end && !isspace((unsigned char)*end))
			end++;
		size_t len = (size_t)(end - p);

		if (len > 6 && !strncmp(p, "ndots:", 6)) {
			unsigned long v = strtoul(p + 6, 0, 10);
			statp->ndots = (unsigned)(v > RES_MAXNDOTS ? RES_MAXNDOTS : v);
		} else if (len > 8 && !strncmp(p, "timeout:", 8)) {
			unsigned long v = strtoul(p + 8, 0, 10);
			if (v < 1) v = 1;
			if (v > RES_MAXRETRANS) v = RES_MAXRETRANS;
			statp->retrans = (int)v;
		} else if (len > 9 && !strncmp(p, "attempts:", 9)) {
			unsigned long v = strtoul(p + 9, 0, 10);
			if (v < 1) v = 1;
			if (v > RES_MAXRETRY) v = RES_MAXRETRY;
			statp->retry = (int)v;
		} else {
			for (size_t i = 0; i < sizeof(res_flag_opts) / sizeof(res_flag_opts[0]); i++) {
				if (len == res_flag_opts[i].len &&
				    !memcmp(p, res_flag_opts[i].name, len)) {
					statp->options |= res_flag_opts[i].flag;
					break;
				}
			}
		}
		p = end;
	}
}

static void store_search_list(res_state statp, const char *s)
{
	size_t off = 0;
	int n = 0;

	for (int i = 0; i <= MAXDNSRCH; i++)
		statp->dnsrch[i] = 0;
	statp->defdname[0] = 0;

	while (*s && n < MAXDNSRCH) {
		while (*s && isspace((unsigned char)*s))
			s++;
		if (!*s)
			break;
		const char *end = s;
		while (*end && !isspace((unsigned char)*end))
			end++;
		size_t len = (size_t)(end - s);
		if (len > 0 && off + len + 1 <= sizeof statp->defdname) {
			memcpy(statp->defdname + off, s, len);
			statp->defdname[off + len] = '\0';
			statp->dnsrch[n++] = statp->defdname + off;
			off += len + 1;
		}
		s = end;
	}
	statp->dnsrch[n] = 0;
}

static char *match_directive(char *p, const char *kw, size_t kwlen)
{
	if (strncmp(p, kw, kwlen) != 0 || !isspace((unsigned char)p[kwlen]))
		return 0;
	p += kwlen;
	while (*p && isspace((unsigned char)*p))
		p++;
	return p;
}

static void add_nameserver(res_state statp, const char *tok)
{
	struct address addr;
	if (__lookup_ipliteral(&addr, tok, AF_UNSPEC) <= 0)
		return;

	if (addr.family == AF_INET && statp->nscount < MAXNS) {
		int idx = statp->nscount++;
		statp->nsaddr_list[idx].sin_family = AF_INET;
		statp->nsaddr_list[idx].sin_port = htons(DNS_PORT);
		memcpy(&statp->nsaddr_list[idx].sin_addr, addr.addr, 4);
		statp->_u._ext.nsmap[idx] = (uint16_t)idx;
		if (statp->_u._ext.nscount < MAXNS)
			statp->_u._ext.nscount++;
	} else if (addr.family == AF_INET6 && statp->_u._ext.nscount6 < MAXNS) {
		struct sockaddr_in6 *s6 = calloc(1, sizeof *s6);
		if (s6) {
			s6->sin6_family = AF_INET6;
			s6->sin6_port = htons(DNS_PORT);
			s6->sin6_scope_id = addr.scopeid;
			memcpy(&s6->sin6_addr, addr.addr, 16);
			statp->_u._ext.nsaddrs[statp->_u._ext.nscount6++] = s6;
			if (statp->_u._ext.nscount < MAXNS)
				statp->_u._ext.nscount++;
		}
	}
}

int res_ninit(res_state statp)
{
	char line[512];
	unsigned char _buf[512];
	FILE *f, _f;
	struct timespec ts;

	if (!statp) {
		errno = EINVAL;
		return -1;
	}

	memset(statp, 0, sizeof *statp);
	statp->retrans = RES_TIMEOUT;
	statp->retry = RES_DFLRETRY;
	statp->options = RES_DEFAULT;
	statp->ndots = 1;
	statp->_vcsock = -1;
	for (int i = 0; i < MAXNS; i++)
		statp->_u._ext.nssocks[i] = -1;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	statp->id = (unsigned short)(ts.tv_nsec ^ (uintptr_t)statp);

	f = __fopen_rb_ca(_PATH_RESCONF, &_f, _buf, sizeof _buf);
	if (f) {
		while (fgets(line, sizeof line, f)) {
			char *p, *z, *arg;
			if (!strchr(line, '\n') && !feof(f)) {
				int c;
				do c = getc(f);
				while (c != '\n' && c != EOF);
				continue;
			}
			for (p = line; *p && isspace((unsigned char)*p); p++)
				;
			if (!*p || *p == '#' || *p == ';')
				continue;
			if ((z = strchr(p, '#'))) *z = 0;
			if ((z = strchr(p, ';'))) *z = 0;

			if ((arg = match_directive(p, "nameserver", 10))) {
				for (z = arg; *z && !isspace((unsigned char)*z); z++)
					;
				*z = 0;
				add_nameserver(statp, arg);
			} else if ((arg = match_directive(p, "domain", 6))) {
				for (z = arg; *z && !isspace((unsigned char)*z); z++)
					;
				*z = 0;
				store_search_list(statp, arg);
			} else if ((arg = match_directive(p, "search", 6))) {
				store_search_list(statp, arg);
			} else if ((arg = match_directive(p, "options", 7))) {
				apply_res_options(statp, arg);
			}
		}
		__fclose_ca(f);
	}

	if (!libc.secure) {
		const char *env = getenv("LOCALDOMAIN");
		if (env && *env)
			store_search_list(statp, env);
		env = getenv("RES_OPTIONS");
		if (env && *env)
			apply_res_options(statp, env);
	}

	if (statp->nscount == 0 && statp->_u._ext.nscount6 == 0) {
		statp->nsaddr_list[0].sin_family = AF_INET;
		statp->nsaddr_list[0].sin_port = htons(DNS_PORT);
		statp->nsaddr_list[0].sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		statp->nscount = 1;
		statp->_u._ext.nscount = 1;
		statp->_u._ext.nsmap[0] = 0;
	}

	statp->options |= RES_INIT;
	return 0;
}

void res_nclose(res_state statp)
{
	if (!statp || !(statp->options & RES_INIT))
		return;

	if (statp->_vcsock >= 0) {
		__syscall(SYS_close, statp->_vcsock);
		statp->_vcsock = -1;
	}
	for (int i = 0; i < MAXNS; i++) {
		if (statp->_u._ext.nssocks[i] >= 0) {
			__syscall(SYS_close, statp->_u._ext.nssocks[i]);
			statp->_u._ext.nssocks[i] = -1;
		}
		if (statp->_u._ext.nsaddrs[i]) {
			free(statp->_u._ext.nsaddrs[i]);
			statp->_u._ext.nsaddrs[i] = 0;
		}
	}
	for (int i = 0; i <= MAXDNSRCH; i++)
		statp->dnsrch[i] = 0;
	statp->nscount = 0;
	statp->_u._ext.nscount = 0;
	statp->_u._ext.nscount6 = 0;
	statp->_u._ext.nsinit = 0;
	statp->options &= ~RES_INIT;
}

int res_init(void)
{
	return res_ninit(__res_state());
}

weak_alias(res_init, __res_init);
weak_alias(res_ninit, __res_ninit);
weak_alias(res_nclose, __res_nclose);
