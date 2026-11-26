#include "f128_soft.h"

long double j1l(long double x)
{
	return __f128_to_ld80(__f128_j1(__f128_from_ld80(x)));
}

long double y1l(long double x)
{
	return __f128_to_ld80(__f128_y1(__f128_from_ld80(x)));
}
