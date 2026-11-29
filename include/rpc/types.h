#ifndef _RPC_TYPES_H
#define _RPC_TYPES_H

#include <features.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/statfs.h>
#include <sys/time.h>
#include <sys/param.h>
#include <netinet/in.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int bool_t;
typedef int enum_t;

typedef unsigned long rpcprog_t;
typedef unsigned long rpcvers_t;
typedef unsigned long rpcproc_t;
typedef unsigned long rpcprot_t;
typedef unsigned long rpcport_t;

#if !defined(_GNU_SOURCE) && !defined(_BSD_SOURCE)
typedef char *caddr_t;
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
__extension__ typedef long long quad_t;
__extension__ typedef unsigned long long u_quad_t;
#endif

typedef long daddr_t;

#ifndef FALSE
#define FALSE 0
#endif
#ifndef TRUE
#define TRUE 1
#endif
#ifndef NULL
#define NULL 0
#endif

#define __dontcare__ -1

#ifndef MAXHOSTNAMELEN
#define MAXHOSTNAMELEN 64
#endif

#ifndef INADDR_LOOPBACK
#define INADDR_LOOPBACK ((u_long)0x7F000001)
#endif

#ifndef mem_alloc
#define mem_alloc(bsize) malloc(bsize)
#endif
#ifndef mem_free
#define mem_free(ptr, bsize) free(ptr)
#endif

#ifdef __cplusplus
}
#endif

#endif
