#include "f128_soft.h"

long double jnl(int n, long double x)
{
	return __f128_to_ld80(__f128_jn(n, __f128_from_ld80(x)));
}

long double ynl(int n, long double x)
{
	return __f128_to_ld80(__f128_yn(n, __f128_from_ld80(x)));
}
