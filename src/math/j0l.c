#include "f128_soft.h"

long double j0l(long double x)
{
	return __f128_to_ld80(__f128_j0(__f128_from_ld80(x)));
}

long double y0l(long double x)
{
	return __f128_to_ld80(__f128_y0(__f128_from_ld80(x)));
}
