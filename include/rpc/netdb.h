#ifndef _RPC_NETDB_H
#define _RPC_NETDB_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_size_t
#include <bits/alltypes.h>

/* Coordinate with external RPC headers (e.g. libtirpc <rpc/rpcent.h>) that
 * guard struct rpcent via _RPC_RPCENT_H or autoconf's HAVE_STRUCT_RPCENT. */
#if !defined(_RPC_RPCENT_H) || defined(HAVE_STRUCT_RPCENT)
#ifndef _RPC_RPCENT_H
#define _RPC_RPCENT_H
#endif
struct rpcent {
	char *r_name;
	char **r_aliases;
	int r_number;
};
#endif

void setrpcent(int);
void endrpcent(void);
struct rpcent *getrpcent(void);
struct rpcent *getrpcbyname(const char *);
struct rpcent *getrpcbynumber(int);
int getrpcent_r(struct rpcent *__restrict, char *__restrict, size_t, struct rpcent **__restrict);
int getrpcbyname_r(const char *__restrict, struct rpcent *__restrict, char *__restrict, size_t, struct rpcent **__restrict);
int getrpcbynumber_r(int, struct rpcent *__restrict, char *__restrict, size_t, struct rpcent **__restrict);

#ifdef __cplusplus
}
#endif

#endif
