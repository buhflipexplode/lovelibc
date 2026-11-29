#include <rpc/xdr.h>
#include <stdlib.h>

bool_t xdr_reference(XDR *xdrs, caddr_t *xpp, u_int size, xdrproc_t proc)
{
	caddr_t loc = *xpp;
	int allocated = 0;
	bool_t stat;

	if (loc == NULL) {
		switch (xdrs->x_op) {
		case XDR_FREE:
			return TRUE;
		case XDR_ENCODE:
			return FALSE;
		case XDR_DECODE:
			loc = calloc(1, size ? size : 1);
			if (loc == NULL)
				return FALSE;
			*xpp = loc;
			allocated = 1;
			break;
		default:
			return FALSE;
		}
	}

	stat = (*proc)(xdrs, loc, (u_int)-1);

	if (xdrs->x_op == XDR_FREE) {
		free(loc);
		*xpp = NULL;
	} else if (!stat && allocated) {
		free(loc);
		*xpp = NULL;
	}
	return stat;
}

bool_t xdr_pointer(XDR *xdrs, char **objpp, u_int obj_size, xdrproc_t xdr_obj)
{
	bool_t more_data = (*objpp != NULL);
	if (!xdr_bool(xdrs, &more_data))
		return FALSE;
	if (!more_data) {
		*objpp = NULL;
		return TRUE;
	}
	return xdr_reference(xdrs, objpp, obj_size, xdr_obj);
}
