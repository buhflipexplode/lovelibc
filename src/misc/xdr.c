#include <limits.h>
#include <rpc/xdr.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void xdr_free(xdrproc_t proc, char *objp)
{
	XDR x;
	memset(&x, 0, sizeof x);
	x.x_op = XDR_FREE;
	(*proc)(&x, objp);
}

bool_t xdr_void(void)
{
	return TRUE;
}

bool_t xdr_int(XDR *xdrs, int *ip)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		if (sizeof(int) > 4 && (int)(int32_t)*ip != *ip)
			return FALSE;
		v = (int32_t)*ip;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*ip = (int)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_u_int(XDR *xdrs, u_int *up)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		if (sizeof(u_int) > 4 && (u_int)(uint32_t)*up != *up)
			return FALSE;
		v = (int32_t)(uint32_t)*up;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*up = (u_int)(uint32_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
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
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		if (sizeof(u_long) > 4 && (u_long)(uint32_t)*ulp != *ulp)
			return FALSE;
		v = (int32_t)(uint32_t)*ulp;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*ulp = (u_long)(uint32_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_short(XDR *xdrs, short *sp)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)*sp;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*sp = (short)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_u_short(XDR *xdrs, u_short *usp)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)(uint32_t)*usp;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*usp = (u_short)(uint32_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_char(XDR *xdrs, char *cp)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)*cp;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*cp = (char)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_u_char(XDR *xdrs, u_char *ucp)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)(uint32_t)*ucp;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*ucp = (u_char)(uint32_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_bool(XDR *xdrs, bool_t *bp)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = *bp ? 1 : 0;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*bp = (v != 0) ? TRUE : FALSE;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_enum(XDR *xdrs, enum_t *ep)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)*ep;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*ep = (enum_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_int8_t(XDR *xdrs, int8_t *p)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)*p;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*p = (int8_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_uint8_t(XDR *xdrs, uint8_t *p)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)(uint32_t)*p;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*p = (uint8_t)(uint32_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_int16_t(XDR *xdrs, int16_t *p)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)*p;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*p = (int16_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_uint16_t(XDR *xdrs, uint16_t *p)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)(uint32_t)*p;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*p = (uint16_t)(uint32_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_int32_t(XDR *xdrs, int32_t *p)
{
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		return XDR_PUTINT32(xdrs, p);
	case XDR_DECODE:
		return XDR_GETINT32(xdrs, p);
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_uint32_t(XDR *xdrs, uint32_t *p)
{
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		v = (int32_t)*p;
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		*p = (uint32_t)v;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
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
	uint64_t u;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		u = (uint64_t)*p;
		return xdr_uint64_t(xdrs, &u);
	case XDR_DECODE:
		if (!xdr_uint64_t(xdrs, &u))
			return FALSE;
		*p = (int64_t)u;
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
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
	int32_t v;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		memcpy(&v, fp, 4);
		return XDR_PUTINT32(xdrs, &v);
	case XDR_DECODE:
		if (!XDR_GETINT32(xdrs, &v))
			return FALSE;
		memcpy(fp, &v, 4);
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_double(XDR *xdrs, double *dp)
{
	uint64_t u;
	switch (xdrs->x_op) {
	case XDR_ENCODE:
		memcpy(&u, dp, 8);
		return xdr_uint64_t(xdrs, &u);
	case XDR_DECODE:
		if (!xdr_uint64_t(xdrs, &u))
			return FALSE;
		memcpy(dp, &u, 8);
		return TRUE;
	case XDR_FREE:
		return TRUE;
	}
	return FALSE;
}

bool_t xdr_opaque(XDR *xdrs, caddr_t cp, u_int cnt)
{
	static const char pad[BYTES_PER_XDR_UNIT] = { 0 };
	char crud[BYTES_PER_XDR_UNIT];
	u_int rndup;

	if (cnt == 0)
		return (xdrs->x_op == XDR_ENCODE || xdrs->x_op == XDR_DECODE ||
		        xdrs->x_op == XDR_FREE) ? TRUE : FALSE;

	rndup = cnt % BYTES_PER_XDR_UNIT;
	if (rndup > 0)
		rndup = BYTES_PER_XDR_UNIT - rndup;

	switch (xdrs->x_op) {
	case XDR_ENCODE:
		if (!XDR_PUTBYTES(xdrs, cp, cnt))
			return FALSE;
		if (rndup > 0 && !XDR_PUTBYTES(xdrs, pad, rndup))
			return FALSE;
		return TRUE;
	case XDR_DECODE:
		if (!XDR_GETBYTES(xdrs, cp, cnt))
			return FALSE;
		if (rndup > 0 && !XDR_GETBYTES(xdrs, crud, rndup))
			return FALSE;
		return TRUE;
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
	case XDR_ENCODE:
		if (sp == NULL)
			return FALSE;
		{
			size_t len = strlen(sp);
			if (len > (size_t)maxsize || len > (size_t)UINT_MAX)
				return FALSE;
			size = (u_int)len;
		}
		if (!xdr_u_int(xdrs, &size))
			return FALSE;
		return xdr_opaque(xdrs, sp, size);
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
	return xdr_string(xdrs, cpp, (u_int)-1);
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
			return (*choices->proc)(xdrs, unp, (u_int)-1);
	}
	if (dfault != NULL_xdrproc_t)
		return (*dfault)(xdrs, unp, (u_int)-1);
	return FALSE;
}
