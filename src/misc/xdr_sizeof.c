#include <rpc/xdr.h>
#include <stdint.h>
#include <stdlib.h>

/*
 * Dry-run XDR stream for computing encoded byte length without writing an
 * output buffer: x_handy accumulates total encoded bytes, while x_private /
 * x_base lazily hold a scratch buffer (and its capacity) for callers that
 * write directly into XDR_INLINE() pointers.
 */

static bool_t x_putlong_cnt(XDR *xdrs, const long *lp)
{
	if (sizeof(long) > BYTES_PER_XDR_UNIT && (long)(int32_t)*lp != *lp)
		return FALSE;
	xdrs->x_handy += BYTES_PER_XDR_UNIT;
	return TRUE;
}

static bool_t x_putbytes_cnt(XDR *xdrs, const char *addr, u_int len)
{
	(void)addr;
	xdrs->x_handy += len;
	return TRUE;
}

static u_int x_getpostn_cnt(const XDR *xdrs)
{
	return xdrs->x_handy;
}

static int32_t *x_inline_cnt(XDR *xdrs, u_int len)
{
	if (len == 0)
		return NULL;
	if ((uintptr_t)xdrs->x_base < (uintptr_t)len) {
		void *np = realloc(xdrs->x_private, len);
		if (np == NULL)
			return NULL;
		xdrs->x_private = (caddr_t)np;
		xdrs->x_base = (caddr_t)(uintptr_t)len;
	}
	xdrs->x_handy += len;
	return (int32_t *)xdrs->x_private;
}

static void x_destroy_cnt(XDR *xdrs)
{
	free(xdrs->x_private);
	xdrs->x_private = NULL;
	xdrs->x_base = NULL;
}

static bool_t x_putint32_cnt(XDR *xdrs, const int32_t *ip)
{
	(void)ip;
	xdrs->x_handy += BYTES_PER_XDR_UNIT;
	return TRUE;
}

static bool_t x_getlong_fail(XDR *xdrs, long *lp) { (void)xdrs; (void)lp; return FALSE; }
static bool_t x_getbytes_fail(XDR *xdrs, caddr_t a, u_int l) { (void)xdrs; (void)a; (void)l; return FALSE; }
static bool_t x_setpostn_fail(XDR *xdrs, u_int p) { (void)xdrs; (void)p; return FALSE; }
static bool_t x_getint32_fail(XDR *xdrs, int32_t *ip) { (void)xdrs; (void)ip; return FALSE; }

static struct xdr_ops xdr_sizeof_ops = {
	x_getlong_fail,
	x_putlong_cnt,
	x_getbytes_fail,
	x_putbytes_cnt,
	x_getpostn_cnt,
	x_setpostn_fail,
	x_inline_cnt,
	x_destroy_cnt,
	x_getint32_fail,
	x_putint32_cnt
};

u_long xdr_sizeof(xdrproc_t func, void *data)
{
	XDR x = {
		.x_op = XDR_ENCODE,
		.x_ops = &xdr_sizeof_ops,
	};
	bool_t stat = (*func)(&x, data);
	x_destroy_cnt(&x);
	return stat ? (u_long)x.x_handy : 0UL;
}
