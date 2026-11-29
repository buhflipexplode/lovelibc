#include <limits.h>
#include <rpc/xdr.h>
#include <stdlib.h>

bool_t xdr_array(XDR *xdrs, caddr_t *addrp, u_int *sizep, u_int maxsize,
	u_int elsize, xdrproc_t elproc)
{
	u_int i, c;
	caddr_t target;
	int allocated = 0;

	if (xdrs->x_op == XDR_FREE) {
		target = *addrp;
		c = *sizep;
		if (target == NULL)
			return TRUE;
		for (i = 0; i < c; i++) {
			if (!(*elproc)(xdrs, target + (size_t)i * elsize, (u_int)-1))
				return FALSE;
		}
		free(target);
		*addrp = NULL;
		return TRUE;
	}

	if (!xdr_u_int(xdrs, sizep))
		return FALSE;
	c = *sizep;
	if (c > maxsize)
		return FALSE;
	if (elsize != 0 && c > UINT_MAX / elsize)
		return FALSE;

	target = *addrp;
	if (xdrs->x_op == XDR_DECODE && c > 0 && target == NULL) {
		target = calloc(c, elsize ? elsize : 1);
		if (target == NULL)
			return FALSE;
		*addrp = target;
		allocated = 1;
	}

	for (i = 0; i < c; i++) {
		if (!(*elproc)(xdrs, target + (size_t)i * elsize, (u_int)-1)) {
			if (allocated) {
				XDR fx;
				u_int j;
				fx.x_op = XDR_FREE;
				for (j = 0; j < i; j++)
					(*elproc)(&fx, target + (size_t)j * elsize, (u_int)-1);
				free(target);
				*addrp = NULL;
			}
			return FALSE;
		}
	}
	return TRUE;
}

bool_t xdr_vector(XDR *xdrs, char *basep, u_int nelem, u_int elemsize,
	xdrproc_t xdr_elem)
{
	u_int i;
	for (i = 0; i < nelem; i++) {
		if (!(*xdr_elem)(xdrs, basep + (size_t)i * elemsize, (u_int)-1))
			return FALSE;
	}
	return TRUE;
}
