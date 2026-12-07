#include <rpc/xdr.h>
#include <stdint.h>
#include <string.h>

/*
 * Memory-buffer XDR stream: x_base points to the start of the buffer,
 * x_private tracks the current read/write cursor, and x_handy holds the
 * remaining unread/unwritten byte count.
 */

static bool_t xdrmem_getint32(XDR *xdrs, int32_t *ip)
{
	uint32_t u;
	if (xdrs->x_handy < BYTES_PER_XDR_UNIT)
		return FALSE;
	xdrs->x_handy -= BYTES_PER_XDR_UNIT;
	memcpy(&u, xdrs->x_private, BYTES_PER_XDR_UNIT);
	xdrs->x_private += BYTES_PER_XDR_UNIT;
	*ip = (int32_t)ntohl(u);
	return TRUE;
}

static bool_t xdrmem_putint32(XDR *xdrs, const int32_t *ip)
{
	uint32_t u;
	if (xdrs->x_handy < BYTES_PER_XDR_UNIT)
		return FALSE;
	xdrs->x_handy -= BYTES_PER_XDR_UNIT;
	u = htonl((uint32_t)*ip);
	memcpy(xdrs->x_private, &u, BYTES_PER_XDR_UNIT);
	xdrs->x_private += BYTES_PER_XDR_UNIT;
	return TRUE;
}

static bool_t xdrmem_getlong(XDR *xdrs, long *lp)
{
	int32_t v;
	if (!xdrmem_getint32(xdrs, &v))
		return FALSE;
	*lp = (long)v;
	return TRUE;
}

static bool_t xdrmem_putlong(XDR *xdrs, const long *lp)
{
	int32_t v;
	if (sizeof(long) > BYTES_PER_XDR_UNIT && (long)(int32_t)*lp != *lp)
		return FALSE;
	v = (int32_t)*lp;
	return xdrmem_putint32(xdrs, &v);
}

static bool_t xdrmem_getbytes(XDR *xdrs, caddr_t addr, u_int len)
{
	if (len == 0)
		return TRUE;
	if (xdrs->x_handy < len)
		return FALSE;
	xdrs->x_handy -= len;
	memcpy(addr, xdrs->x_private, len);
	xdrs->x_private += len;
	return TRUE;
}

static bool_t xdrmem_putbytes(XDR *xdrs, const char *addr, u_int len)
{
	if (len == 0)
		return TRUE;
	if (xdrs->x_handy < len)
		return FALSE;
	xdrs->x_handy -= len;
	memcpy(xdrs->x_private, addr, len);
	xdrs->x_private += len;
	return TRUE;
}

static u_int xdrmem_getpostn(const XDR *xdrs)
{
	return (u_int)((uintptr_t)xdrs->x_private - (uintptr_t)xdrs->x_base);
}

static bool_t xdrmem_setpostn(XDR *xdrs, u_int pos)
{
	uintptr_t base = (uintptr_t)xdrs->x_base;
	uintptr_t end = (uintptr_t)xdrs->x_private + xdrs->x_handy;

	if (pos > end - base)
		return FALSE;
	xdrs->x_private = (caddr_t)(base + pos);
	xdrs->x_handy = (u_int)((end - base) - pos);
	return TRUE;
}

static int32_t *xdrmem_inline(XDR *xdrs, u_int len)
{
	int32_t *buf;
	if (xdrs->x_handy < len)
		return NULL;
	xdrs->x_handy -= len;
	buf = (int32_t *)xdrs->x_private;
	xdrs->x_private += len;
	return buf;
}

static void xdrmem_destroy(XDR *xdrs)
{
	(void)xdrs;
}

static struct xdr_ops xdrmem_ops = {
	xdrmem_getlong,
	xdrmem_putlong,
	xdrmem_getbytes,
	xdrmem_putbytes,
	xdrmem_getpostn,
	xdrmem_setpostn,
	xdrmem_inline,
	xdrmem_destroy,
	xdrmem_getint32,
	xdrmem_putint32
};

void xdrmem_create(XDR *xdrs, caddr_t addr, u_int size, enum xdr_op op)
{
	xdrs->x_op = op;
	xdrs->x_ops = &xdrmem_ops;
	xdrs->x_public = NULL;
	xdrs->x_private = addr;
	xdrs->x_base = addr;
	xdrs->x_handy = size;
}
