#ifndef _RPC_NETDB_H
#define _RPC_NETDB_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_size_t
#include <bits/alltypes.h>

struct rpcent {
	char *r_name;
	char **r_aliases;
	int r_number;
};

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
