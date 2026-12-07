#include <limits.h>
#include <rpc/xdr.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*
 * RFC 4506 External Data Representation (XDR) primitive & composite filters.
 * Every scalar item occupies a multiple of BYTES_PER_XDR_UNIT (4 bytes) on
 * the wire in big-endian order; narrower C integer types widen to a signed or
 * unsigned 32-bit XDR unit.
 */

#define XDR_MAX_UNLIMITED ((u_int)-1)

static inline bool_t xdr_io_s32(XDR *xdrs, int32_t *vp)
{
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		return XDR_PUTINT32(xdrs, vp);
	case XDR_DECODE:
		return XDR_GETINT32(xdrs, vp);
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

static inline bool_t xdr_io_u32(XDR *xdrs, uint32_t *vp)
{
	int32_t s = (xdrs->x_op == XDR_ENCODE) ? (int32_t)*vp : 0;
	if (!xdr_io_s32(xdrs, &s))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*vp = (uint32_t)s;
	return TRUE;
}

void xdr_free(xdrproc_t proc, char *objp)
{
	XDR x = {0};
	x.x_op = XDR_FREE;
	(*proc)(&x, objp);
}

bool_t xdr_void(void)
{
	return TRUE;
}

bool_t xdr_int(XDR *xdrs, int *ip)
{
	int32_t v = 0;
	if (xdrs->x_op == XDR_ENCODE) {
		if (sizeof(int) > 4 && (int)(int32_t)*ip != *ip)
			return FALSE;
		v = (int32_t)*ip;
	}
	if (!xdr_io_s32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*ip = (int)v;
	return TRUE;
}

bool_t xdr_u_int(XDR *xdrs, u_int *up)
{
	uint32_t v = 0;
	if (xdrs->x_op == XDR_ENCODE) {
		if (sizeof(u_int) > 4 && (u_int)(uint32_t)*up != *up)
			return FALSE;
		v = (uint32_t)*up;
	}
	if (!xdr_io_u32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*up = (u_int)v;
	return TRUE;
}

bool_t xdr_long(XDR *xdrs, long *lp)
{
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		if (sizeof(long) > 4 && (long)(int32_t)*lp != *lp)
			return FALSE;
		return XDR_PUTLONG(xdrs, lp);
	case XDR_DECODE:
		return XDR_GETLONG(xdrs, lp);
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_u_long(XDR *xdrs, u_long *ulp)
{
	uint32_t v = 0;
	if (xdrs->x_op == XDR_ENCODE) {
		if (sizeof(u_long) > 4 && (u_long)(uint32_t)*ulp != *ulp)
			return FALSE;
		v = (uint32_t)*ulp;
	}
	if (!xdr_io_u32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*ulp = (u_long)v;
	return TRUE;
}

bool_t xdr_short(XDR *xdrs, short *sp)
{
	int32_t v = (xdrs->x_op == XDR_ENCODE) ? (int32_t)*sp : 0;
	if (!xdr_io_s32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*sp = (short)v;
	return TRUE;
}

bool_t xdr_u_short(XDR *xdrs, u_short *usp)
{
	uint32_t v = (xdrs->x_op == XDR_ENCODE) ? (uint32_t)*usp : 0;
	if (!xdr_io_u32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*usp = (u_short)v;
	return TRUE;
}

bool_t xdr_char(XDR *xdrs, char *cp)
{
	int32_t v = (xdrs->x_op == XDR_ENCODE) ? (int32_t)*cp : 0;
	if (!xdr_io_s32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*cp = (char)v;
	return TRUE;
}

bool_t xdr_u_char(XDR *xdrs, u_char *ucp)
{
	uint32_t v = (xdrs->x_op == XDR_ENCODE) ? (uint32_t)*ucp : 0;
	if (!xdr_io_u32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*ucp = (u_char)v;
	return TRUE;
}

bool_t xdr_bool(XDR *xdrs, bool_t *bp)
{
	int32_t v = (xdrs->x_op == XDR_ENCODE) ? (*bp ? 1 : 0) : 0;
	if (!xdr_io_s32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*bp = (v != 0) ? TRUE : FALSE;
	return TRUE;
}

bool_t xdr_enum(XDR *xdrs, enum_t *ep)
{
	int32_t v = (xdrs->x_op == XDR_ENCODE) ? (int32_t)*ep : 0;
	if (!xdr_io_s32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*ep = (enum_t)v;
	return TRUE;
}

bool_t xdr_int8_t(XDR *xdrs, int8_t *p)
{
	int32_t v = (xdrs->x_op == XDR_ENCODE) ? (int32_t)*p : 0;
	if (!xdr_io_s32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*p = (int8_t)v;
	return TRUE;
}

bool_t xdr_uint8_t(XDR *xdrs, uint8_t *p)
{
	uint32_t v = (xdrs->x_op == XDR_ENCODE) ? (uint32_t)*p : 0;
	if (!xdr_io_u32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*p = (uint8_t)v;
	return TRUE;
}

bool_t xdr_int16_t(XDR *xdrs, int16_t *p)
{
	int32_t v = (xdrs->x_op == XDR_ENCODE) ? (int32_t)*p : 0;
	if (!xdr_io_s32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*p = (int16_t)v;
	return TRUE;
}

bool_t xdr_uint16_t(XDR *xdrs, uint16_t *p)
{
	uint32_t v = (xdrs->x_op == XDR_ENCODE) ? (uint32_t)*p : 0;
	if (!xdr_io_u32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*p = (uint16_t)v;
	return TRUE;
}

bool_t xdr_int32_t(XDR *xdrs, int32_t *p)
{
	return xdr_io_s32(xdrs, p);
}

bool_t xdr_uint32_t(XDR *xdrs, uint32_t *p)
{
	return xdr_io_u32(xdrs, p);
}

bool_t xdr_uint64_t(XDR *xdrs, uint64_t *p)
{
	int32_t hi, lo;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		hi = (int32_t)(uint32_t)(*p >> 32);
		lo = (int32_t)(uint32_t)(*p);
		return XDR_PUTINT32(xdrs, &hi) && XDR_PUTINT32(xdrs, &lo);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &hi) || !XDR_GETINT32(xdrs, &lo))
			return FALSE;
		*p = ((uint64_t)(uint32_t)hi << 32) | (uint64_t)(uint32_t)lo;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_int64_t(XDR *xdrs, int64_t *p)
{
	uint64_t u = (xdrs->x_op == XDR_ENCODE) ? (uint64_t)*p : 0;
	if (!xdr_uint64_t(xdrs, &u))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		*p = (int64_t)u;
	return TRUE;
}

bool_t xdr_hyper(XDR *xdrs, quad_t *p)
{
	int64_t v = (xdrs->x_op == XDR_ENCODE) ? (int64_t)*p : 0;
	bool_t ok = xdr_int64_t(xdrs, &v);
	if (ok && xdrs->x_op == XDR_DECODE)
		*p = (quad_t)v;
	return ok;
}

bool_t xdr_u_hyper(XDR *xdrs, u_quad_t *p)
{
	uint64_t v = (xdrs->x_op == XDR_ENCODE) ? (uint64_t)*p : 0;
	bool_t ok = xdr_uint64_t(xdrs, &v);
	if (ok && xdrs->x_op == XDR_DECODE)
		*p = (u_quad_t)v;
	return ok;
}

bool_t xdr_longlong_t(XDR *xdrs, long long *p)
{
	int64_t v = (xdrs->x_op == XDR_ENCODE) ? (int64_t)*p : 0;
	bool_t ok = xdr_int64_t(xdrs, &v);
	if (ok && xdrs->x_op == XDR_DECODE)
		*p = (long long)v;
	return ok;
}

bool_t xdr_u_longlong_t(XDR *xdrs, unsigned long long *p)
{
	uint64_t v = (xdrs->x_op == XDR_ENCODE) ? (uint64_t)*p : 0;
	bool_t ok = xdr_uint64_t(xdrs, &v);
	if (ok && xdrs->x_op == XDR_DECODE)
		*p = (unsigned long long)v;
	return ok;
}

bool_t xdr_quad_t(XDR *xdrs, quad_t *p)
{
	return xdr_hyper(xdrs, p);
}

bool_t xdr_u_quad_t(XDR *xdrs, u_quad_t *p)
{
	return xdr_u_hyper(xdrs, p);
}

bool_t xdr_float(XDR *xdrs, float *fp)
{
	int32_t v = 0;
	if (xdrs->x_op == XDR_ENCODE)
		memcpy(&v, fp, sizeof(float));
	if (!xdr_io_s32(xdrs, &v))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		memcpy(fp, &v, sizeof(float));
	return TRUE;
}

bool_t xdr_double(XDR *xdrs, double *dp)
{
	uint64_t u = 0;
	if (xdrs->x_op == XDR_ENCODE)
		memcpy(&u, dp, sizeof(double));
	if (!xdr_uint64_t(xdrs, &u))
		return FALSE;
	if (xdrs->x_op == XDR_DECODE)
		memcpy(dp, &u, sizeof(double));
	return TRUE;
}

bool_t xdr_opaque(XDR *xdrs, caddr_t cp, u_int cnt)
{
	static const char zero_pad[BYTES_PER_XDR_UNIT] = { 0 };
	char discard[BYTES_PER_XDR_UNIT];
	u_int pad;

	if (cnt == 0) {
		return (xdrs->x_op == XDR_ENCODE || xdrs->x_op == XDR_DECODE ||
		        xdrs->x_op == XDR_FREE) ? TRUE : FALSE;
	}

	pad = (BYTES_PER_XDR_UNIT - (cnt % BYTES_PER_XDR_UNIT)) % BYTES_PER_XDR_UNIT;

	switch (xdrs->x_op) {
	case XDR_ENCODE:
		if (!XDR_PUTBYTES(xdrs, cp, cnt))
			return FALSE;
		return (pad == 0 || XDR_PUTBYTES(xdrs, zero_pad, pad)) ? TRUE : FALSE;
	case XDR_DECODE:
		if (!XDR_GETBYTES(xdrs, cp, cnt))
			return FALSE;
		return (pad == 0 || XDR_GETBYTES(xdrs, discard, pad)) ? TRUE : FALSE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_bytes(XDR *xdrs, char **cpp, u_int *sizep, u_int maxsize)
{
	u_int nodesize;
	int allocated = 0;

	if (xdrs->x_op == XDR_FREE) {
		free(*cpp);
		*cpp = NULL;
		return TRUE;
	}
	if (!xdr_u_int(xdrs, sizep))
		return FALSE;
	nodesize = *sizep;
	if (nodesize > maxsize)
		return FALSE;
	if (xdrs->x_op == XDR_DECODE && nodesize > 0 && *cpp == NULL) {
		*cpp = calloc(1, nodesize);
		if (*cpp == NULL)
			return FALSE;
		allocated = 1;
	}
	if (!xdr_opaque(xdrs, *cpp, nodesize)) {
		if (allocated) {
			free(*cpp);
			*cpp = NULL;
		}
		return FALSE;
	}
	return TRUE;
}

bool_t xdr_netobj(XDR *xdrs, struct netobj *np)
{
	return xdr_bytes(xdrs, &np->n_bytes, &np->n_len, MAX_NETOBJ_SZ);
}

bool_t xdr_string(XDR *xdrs, char **cpp, u_int maxsize)
{
	char *sp = *cpp;
	u_int size = 0;
	int allocated = 0;

	switch (xdrs->x_op) {
	case XDR_FREE:
		free(sp);
		*cpp = NULL;
		return TRUE;
	case XDR_ENCODE: {
		if (sp == NULL)
			return FALSE;
		size_t len = strlen(sp);
		if (len > (size_t)maxsize || len > (size_t)UINT_MAX)
			return FALSE;
		size = (u_int)len;
		return xdr_u_int(xdrs, &size) && xdr_opaque(xdrs, sp, size);
	}
	case XDR_DECODE:
		if (!xdr_u_int(xdrs, &size))
			return FALSE;
		if (size > maxsize || size > UINT_MAX - 1)
			return FALSE;
		if (sp == NULL) {
			sp = malloc((size_t)size + 1);
			if (sp == NULL)
				return FALSE;
			*cpp = sp;
			allocated = 1;
		}
		sp[size] = '\0';
		if (!xdr_opaque(xdrs, sp, size)) {
			if (allocated) {
				free(sp);
				*cpp = NULL;
			}
			return FALSE;
		}
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_wrapstring(XDR *xdrs, char **cpp)
{
	return xdr_string(xdrs, cpp, XDR_MAX_UNLIMITED);
}

bool_t xdr_union(XDR *xdrs, enum_t *dscmp, char *unp,
	const struct xdr_discrim *choices, xdrproc_t dfault)
{
	enum_t dscm;

	if (!xdr_enum(xdrs, dscmp))
		return FALSE;
	dscm = *dscmp;
	for (; choices && choices->proc != NULL_xdrproc_t; choices++) {
		if (choices->value == dscm)
			return (*choices->proc)(xdrs, unp, XDR_MAX_UNLIMITED);
	}
	if (dfault != NULL_xdrproc_t)
		return (*dfault)(xdrs, unp, XDR_MAX_UNLIMITED);
	return FALSE;
}
