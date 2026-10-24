#ifndef _ARPA_INET_H
#define	_ARPA_INET_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>
#include <netinet/in.h>

uint32_t htonl(uint32_t);
uint16_t htons(uint16_t);
uint32_t ntohl(uint32_t);
uint16_t ntohs(uint16_t);

in_addr_t inet_addr (const char *);
in_addr_t inet_network (const char *);
char *inet_ntoa (struct in_addr);
int inet_pton (int, const char *__restrict, void *__restrict);
const char *inet_ntop (int, const void *__restrict, char *__restrict, socklen_t);

int inet_aton (const char *, struct in_addr *);
struct in_addr inet_makeaddr(in_addr_t, in_addr_t);
in_addr_t inet_lnaof(struct in_addr);
in_addr_t inet_netof(struct in_addr);

#ifdef __FORTIFY_LEVEL
const char *__inet_ntop_chk(int, const void *__restrict, char *__restrict, socklen_t, __SIZE_TYPE__);
int __inet_pton_chk(int, const char *__restrict, void *__restrict, __SIZE_TYPE__);

const char *__fortify_inet_ntop(int, const void *__restrict, char *__restrict, socklen_t) __asm__("inet_ntop");
int __fortify_inet_pton(int, const char *__restrict, void *__restrict) __asm__("inet_pton");

__fortify_inline const char *inet_ntop(int __af, const void *__restrict __src, char *__restrict const __dst __fortify_pos1, socklen_t __size)
{
	__SIZE_TYPE__ __sz = __bos(__dst);
	if (__sz != (__SIZE_TYPE__)-1 && (!__builtin_constant_p(__size) || __size > __sz))
		return __inet_ntop_chk(__af, __src, __dst, __size, __sz);
	return __fortify_inet_ntop(__af, __src, __dst, __size);
}

__fortify_inline int inet_pton(int __af, const char *__restrict __src, void *__restrict const __dst __fortify_pos1)
{
	__SIZE_TYPE__ __sz = __bos(__dst);
	if (__sz != (__SIZE_TYPE__)-1)
		return __inet_pton_chk(__af, __src, __dst, __sz);
	return __fortify_inet_pton(__af, __src, __dst);
}
#endif

#ifdef __cplusplus
}
#endif

#endif
