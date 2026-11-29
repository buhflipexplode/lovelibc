#ifndef _RPC_XDR_H
#define _RPC_XDR_H

#include <rpc/types.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum xdr_op {
	XDR_ENCODE = 0,
	XDR_DECODE = 1,
	XDR_FREE = 2
};

#define BYTES_PER_XDR_UNIT 4
#define RNDUP(x) ((((x) + BYTES_PER_XDR_UNIT - 1) & ~(BYTES_PER_XDR_UNIT - 1)))

typedef struct XDR XDR;

struct xdr_ops {
	bool_t (*x_getlong)(XDR *__xdrs, long *__lp);
	bool_t (*x_putlong)(XDR *__xdrs, const long *__lp);
	bool_t (*x_getbytes)(XDR *__xdrs, caddr_t __addr, u_int __len);
	bool_t (*x_putbytes)(XDR *__xdrs, const char *__addr, u_int __len);
	u_int (*x_getpostn)(const XDR *__xdrs);
	bool_t (*x_setpostn)(XDR *__xdrs, u_int __pos);
	int32_t *(*x_inline)(XDR *__xdrs, u_int __len);
	void (*x_destroy)(XDR *__xdrs);
	bool_t (*x_getint32)(XDR *__xdrs, int32_t *__ip);
	bool_t (*x_putint32)(XDR *__xdrs, const int32_t *__ip);
};

struct XDR {
	enum xdr_op x_op;
	struct xdr_ops *x_ops;
	caddr_t x_public;
	caddr_t x_private;
	caddr_t x_base;
	u_int x_handy;
};

typedef bool_t (*xdrproc_t)(XDR *, void *, ...);
#define NULL_xdrproc_t ((xdrproc_t)0)

struct xdr_discrim {
	int value;
	xdrproc_t proc;
};

#define MAX_NETOBJ_SZ 1024

struct netobj {
	u_int n_len;
	char *n_bytes;
};
typedef struct netobj netobj;

#define XDR_GETINT32(xdrs, int32p)   (*(xdrs)->x_ops->x_getint32)(xdrs, int32p)
#define xdr_getint32(xdrs, int32p)   (*(xdrs)->x_ops->x_getint32)(xdrs, int32p)
#define XDR_PUTINT32(xdrs, int32p)   (*(xdrs)->x_ops->x_putint32)(xdrs, int32p)
#define xdr_putint32(xdrs, int32p)   (*(xdrs)->x_ops->x_putint32)(xdrs, int32p)

#define XDR_GETLONG(xdrs, longp)     (*(xdrs)->x_ops->x_getlong)(xdrs, longp)
#define xdr_getlong(xdrs, longp)     (*(xdrs)->x_ops->x_getlong)(xdrs, longp)
#define XDR_PUTLONG(xdrs, longp)     (*(xdrs)->x_ops->x_putlong)(xdrs, longp)
#define xdr_putlong(xdrs, longp)     (*(xdrs)->x_ops->x_putlong)(xdrs, longp)

#define XDR_GETBYTES(xdrs, addr, len) (*(xdrs)->x_ops->x_getbytes)(xdrs, addr, len)
#define xdr_getbytes(xdrs, addr, len) (*(xdrs)->x_ops->x_getbytes)(xdrs, addr, len)
#define XDR_PUTBYTES(xdrs, addr, len) (*(xdrs)->x_ops->x_putbytes)(xdrs, addr, len)
#define xdr_putbytes(xdrs, addr, len) (*(xdrs)->x_ops->x_putbytes)(xdrs, addr, len)

#define XDR_GETPOS(xdrs)             (*(xdrs)->x_ops->x_getpostn)(xdrs)
#define xdr_getpos(xdrs)             (*(xdrs)->x_ops->x_getpostn)(xdrs)
#define XDR_SETPOS(xdrs, pos)        (*(xdrs)->x_ops->x_setpostn)(xdrs, pos)
#define xdr_setpos(xdrs, pos)        (*(xdrs)->x_ops->x_setpostn)(xdrs, pos)

#define XDR_INLINE(xdrs, len)        (*(xdrs)->x_ops->x_inline)(xdrs, len)
#define xdr_inline(xdrs, len)        (*(xdrs)->x_ops->x_inline)(xdrs, len)

#define XDR_DESTROY(xdrs) \
	((xdrs)->x_ops->x_destroy ? (*(xdrs)->x_ops->x_destroy)(xdrs) : (void)0)
#define xdr_destroy(xdrs) XDR_DESTROY(xdrs)

#define IXDR_GET_INT32(buf)          ((int32_t)ntohl((uint32_t)*(buf)++))
#define IXDR_PUT_INT32(buf, v)       (*(buf)++ = (int32_t)htonl((uint32_t)(v)))
#define IXDR_GET_U_INT32(buf)        ((uint32_t)IXDR_GET_INT32(buf))
#define IXDR_PUT_U_INT32(buf, v)     IXDR_PUT_INT32(buf, (int32_t)(v))
#define IXDR_GET_LONG(buf)           ((long)IXDR_GET_INT32(buf))
#define IXDR_PUT_LONG(buf, v)        ((long)IXDR_PUT_INT32(buf, (long)(v)))
#define IXDR_GET_U_LONG(buf)         ((u_long)IXDR_GET_U_INT32(buf))
#define IXDR_PUT_U_LONG(buf, v)      ((u_long)IXDR_PUT_INT32(buf, (u_long)(v)))
#define IXDR_GET_BOOL(buf)           ((bool_t)IXDR_GET_INT32(buf))
#define IXDR_PUT_BOOL(buf, v)        IXDR_PUT_INT32(buf, (v) ? 1 : 0)
#define IXDR_GET_ENUM(buf, t)        ((t)IXDR_GET_INT32(buf))
#define IXDR_PUT_ENUM(buf, v)        IXDR_PUT_INT32(buf, (int32_t)(v))
#define IXDR_GET_SHORT(buf)          ((short)IXDR_GET_INT32(buf))
#define IXDR_PUT_SHORT(buf, v)       IXDR_PUT_INT32(buf, (short)(v))
#define IXDR_GET_U_SHORT(buf)        ((u_short)IXDR_GET_U_INT32(buf))
#define IXDR_PUT_U_SHORT(buf, v)     IXDR_PUT_INT32(buf, (u_short)(v))

void xdrmem_create(XDR *, caddr_t, u_int, enum xdr_op);
u_long xdr_sizeof(xdrproc_t, void *);
void xdr_free(xdrproc_t, char *);

bool_t xdr_void(void);
bool_t xdr_int(XDR *, int *);
bool_t xdr_u_int(XDR *, u_int *);
bool_t xdr_long(XDR *, long *);
bool_t xdr_u_long(XDR *, u_long *);
bool_t xdr_short(XDR *, short *);
bool_t xdr_u_short(XDR *, u_short *);
bool_t xdr_char(XDR *, char *);
bool_t xdr_u_char(XDR *, u_char *);
bool_t xdr_bool(XDR *, bool_t *);
bool_t xdr_enum(XDR *, enum_t *);

bool_t xdr_int8_t(XDR *, int8_t *);
bool_t xdr_uint8_t(XDR *, uint8_t *);
bool_t xdr_int16_t(XDR *, int16_t *);
bool_t xdr_uint16_t(XDR *, uint16_t *);
bool_t xdr_int32_t(XDR *, int32_t *);
bool_t xdr_uint32_t(XDR *, uint32_t *);
bool_t xdr_int64_t(XDR *, int64_t *);
bool_t xdr_uint64_t(XDR *, uint64_t *);
bool_t xdr_hyper(XDR *, quad_t *);
bool_t xdr_u_hyper(XDR *, u_quad_t *);
__extension__ bool_t xdr_longlong_t(XDR *, long long *);
__extension__ bool_t xdr_u_longlong_t(XDR *, unsigned long long *);
bool_t xdr_quad_t(XDR *, quad_t *);
bool_t xdr_u_quad_t(XDR *, u_quad_t *);

bool_t xdr_float(XDR *, float *);
bool_t xdr_double(XDR *, double *);

bool_t xdr_opaque(XDR *, caddr_t, u_int);
bool_t xdr_bytes(XDR *, char **, u_int *, u_int);
bool_t xdr_string(XDR *, char **, u_int);
bool_t xdr_wrapstring(XDR *, char **);
bool_t xdr_array(XDR *, caddr_t *, u_int *, u_int, u_int, xdrproc_t);
bool_t xdr_vector(XDR *, char *, u_int, u_int, xdrproc_t);
bool_t xdr_reference(XDR *, caddr_t *, u_int, xdrproc_t);
bool_t xdr_pointer(XDR *, char **, u_int, xdrproc_t);
bool_t xdr_union(XDR *, enum_t *, char *, const struct xdr_discrim *, xdrproc_t);
bool_t xdr_netobj(XDR *, struct netobj *);

#ifdef __cplusplus
}
#endif

#endif
