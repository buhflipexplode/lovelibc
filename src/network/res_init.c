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

static void apply_res_options(res_state statp, const char *s)
{
	const char *p = s;

	while (*p) {
		const char *end;
		size_t len;
		while (*p && isspace((unsigned char)*p))
			p++;
		if (!*p)
			break;
		end = p;
		while (*end && !isspace((unsigned char)*end))
			end++;
		len = (size_t)(end - p);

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
		} else if (len == 5 && !strncmp(p, "debug", 5)) {
			statp->options |= RES_DEBUG;
		} else if ((len == 6 && !strncmp(p, "use-vc", 6)) ||
			   (len == 5 && !strncmp(p, "usevc", 5))) {
			statp->options |= RES_USEVC;
		} else if (len == 6 && !strncmp(p, "rotate", 6)) {
			statp->options |= RES_ROTATE;
		} else if (len == 5 && !strncmp(p, "edns0", 5)) {
			statp->options |= RES_USE_EDNS0;
		} else if (len == 12 && !strncmp(p, "no-tld-query", 12)) {
			statp->options |= RES_NOTLDQUERY;
		} else if (len == 8 && !strncmp(p, "trust-ad", 8)) {
			statp->options |= RES_TRUSTAD;
		} else if (len == 7 && !strncmp(p, "no-aaaa", 7)) {
			statp->options |= RES_NOAAAA;
		} else if (len == 14 && !strncmp(p, "single-request", 14)) {
			statp->options |= RES_SNGLKUP;
		} else if (len == 21 && !strncmp(p, "single-request-reopen", 21)) {
			statp->options |= RES_SNGLKUPREOP;
		}
		p = end;
	}
}

static void store_search_list(res_state statp, const char *s)
{
	size_t off = 0;
	int n = 0;
	int i;

	for (i = 0; i <= MAXDNSRCH; i++)
		statp->dnsrch[i] = 0;
	statp->defdname[0] = 0;

	while (*s && n < MAXDNSRCH) {
		const char *end;
		size_t len;
		while (*s && isspace((unsigned char)*s))
			s++;
		if (!*s)
			break;
		end = s;
		while (*end && !isspace((unsigned char)*end))
			end++;
		len = (size_t)(end - s);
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

int res_ninit(res_state statp)
{
	char line[512];
	unsigned char _buf[512];
	FILE *f, _f;
	struct timespec ts;
	int i;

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
	for (i = 0; i < MAXNS; i++)
		statp->_u._ext.nssocks[i] = -1;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	statp->id = (unsigned short)(ts.tv_nsec ^ (uintptr_t)statp);

	f = __fopen_rb_ca(_PATH_RESCONF, &_f, _buf, sizeof _buf);
	if (f) {
		while (fgets(line, sizeof line, f)) {
			char *p, *z;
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

			if (!strncmp(p, "nameserver", 10) && isspace((unsigned char)p[10])) {
				struct address addr;
				for (p += 10; *p && isspace((unsigned char)*p); p++)
					;
				for (z = p; *z && !isspace((unsigned char)*z); z++)
					;
				*z = 0;
				if (__lookup_ipliteral(&addr, p, AF_UNSPEC) > 0) {
					if (addr.family == AF_INET && statp->nscount < MAXNS) {
						int idx = statp->nscount++;
						statp->nsaddr_list[idx].sin_family = AF_INET;
						statp->nsaddr_list[idx].sin_port = htons(53);
						memcpy(&statp->nsaddr_list[idx].sin_addr, addr.addr, 4);
						statp->_u._ext.nsmap[idx] = (uint16_t)idx;
						if (statp->_u._ext.nscount < MAXNS)
							statp->_u._ext.nscount++;
					} else if (addr.family == AF_INET6 && statp->_u._ext.nscount6 < MAXNS) {
						struct sockaddr_in6 *s6 = calloc(1, sizeof *s6);
						if (s6) {
							s6->sin6_family = AF_INET6;
							s6->sin6_port = htons(53);
							s6->sin6_scope_id = addr.scopeid;
							memcpy(&s6->sin6_addr, addr.addr, 16);
							statp->_u._ext.nsaddrs[statp->_u._ext.nscount6++] = s6;
							if (statp->_u._ext.nscount < MAXNS)
								statp->_u._ext.nscount++;
						}
					}
				}
			} else if (!strncmp(p, "domain", 6) && isspace((unsigned char)p[6])) {
				for (p += 6; *p && isspace((unsigned char)*p); p++)
					;
				for (z = p; *z && !isspace((unsigned char)*z); z++)
					;
				*z = 0;
				store_search_list(statp, p);
			} else if (!strncmp(p, "search", 6) && isspace((unsigned char)p[6])) {
				store_search_list(statp, p + 6);
			} else if (!strncmp(p, "options", 7) && isspace((unsigned char)p[7])) {
				apply_res_options(statp, p + 7);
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
		statp->nsaddr_list[0].sin_port = htons(53);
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
	int i;

	if (!statp || !(statp->options & RES_INIT))
		return;

	if (statp->_vcsock >= 0) {
		__syscall(SYS_close, statp->_vcsock);
		statp->_vcsock = -1;
	}
	for (i = 0; i < MAXNS; i++) {
		if (statp->_u._ext.nssocks[i] >= 0) {
			__syscall(SYS_close, statp->_u._ext.nssocks[i]);
			statp->_u._ext.nssocks[i] = -1;
		}
		if (statp->_u._ext.nsaddrs[i]) {
			free(statp->_u._ext.nsaddrs[i]);
			statp->_u._ext.nsaddrs[i] = 0;
		}
	}
	for (i = 0; i <= MAXDNSRCH; i++)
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
