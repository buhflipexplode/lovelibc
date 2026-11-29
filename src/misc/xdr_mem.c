#include <rpc/xdr.h>
#include <stdint.h>
#include <string.h>

static bool_t xdrmem_getlong(XDR *xdrs, long *lp)
{
	uint32_t u;
	if (xdrs->x_handy < 4)
		return FALSE;
	xdrs->x_handy -= 4;
	memcpy(&u, xdrs->x_private, 4);
	xdrs->x_private += 4;
	*lp = (long)(int32_t)ntohl(u);
	return TRUE;
}

static bool_t xdrmem_putlong(XDR *xdrs, const long *lp)
{
	uint32_t u;
	if (sizeof(long) > 4 && (long)(int32_t)*lp != *lp)
		return FALSE;
	if (xdrs->x_handy < 4)
		return FALSE;
	xdrs->x_handy -= 4;
	u = htonl((uint32_t)(int32_t)*lp);
	memcpy(xdrs->x_private, &u, 4);
	xdrs->x_private += 4;
	return TRUE;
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
	uintptr_t last = (uintptr_t)xdrs->x_private + xdrs->x_handy;
	uintptr_t target = base + pos;

	if (target < base || target > last)
		return FALSE;
	xdrs->x_private = (caddr_t)target;
	xdrs->x_handy = (u_int)(last - target);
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

static bool_t xdrmem_getint32(XDR *xdrs, int32_t *ip)
{
	uint32_t u;
	if (xdrs->x_handy < 4)
		return FALSE;
	xdrs->x_handy -= 4;
	memcpy(&u, xdrs->x_private, 4);
	xdrs->x_private += 4;
	*ip = (int32_t)ntohl(u);
	return TRUE;
}

static bool_t xdrmem_putint32(XDR *xdrs, const int32_t *ip)
{
	uint32_t u;
	if (xdrs->x_handy < 4)
		return FALSE;
	xdrs->x_handy -= 4;
	u = htonl((uint32_t)*ip);
	memcpy(xdrs->x_private, &u, 4);
	xdrs->x_private += 4;
	return TRUE;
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
