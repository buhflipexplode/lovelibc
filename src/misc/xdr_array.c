#include <limits.h>
#include <rpc/xdr.h>
#include <stdlib.h>

bool_t xdr_array(XDR *xdrs, caddr_t *addrp, u_int *sizep, u_int maxsize,
	u_int elsize, xdrproc_t elproc)
{
	u_int i, count;
	caddr_t target;
	int allocated = 0;

	if (xdrs->x_op == XDR_FREE) {
		target = *addrp;
		count = *sizep;
		if (target == NULL)
			return TRUE;
		for (i = 0; i < count; i++) {
			if (!(*elproc)(xdrs, target + (size_t)i * elsize, UINT_MAX))
				return FALSE;
		}
		free(target);
		*addrp = NULL;
		return TRUE;
	}

	if (!xdr_u_int(xdrs, sizep))
		return FALSE;
	count = *sizep;
	if (count > maxsize || (elsize != 0 && count > UINT_MAX / elsize))
		return FALSE;

	target = *addrp;
	if (xdrs->x_op == XDR_DECODE && count > 0 && target == NULL) {
		target = calloc(count, elsize ? elsize : 1);
		if (target == NULL)
			return FALSE;
		*addrp = target;
		allocated = 1;
	}

	for (i = 0; i < count; i++) {
		if (!(*elproc)(xdrs, target + (size_t)i * elsize, UINT_MAX)) {
			if (allocated) {
				XDR fx = { .x_op = XDR_FREE };
				for (u_int j = 0; j < i; j++)
					(*elproc)(&fx, target + (size_t)j * elsize, UINT_MAX);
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
	for (u_int i = 0; i < nelem; i++) {
		if (!(*xdr_elem)(xdrs, basep + (size_t)i * elemsize, UINT_MAX))
			return FALSE;
	}
	return TRUE;
}
