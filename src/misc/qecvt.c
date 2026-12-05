#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *qecvt(long double x, int n, int *dp, int *sign)
{
	static char buf[64];
	char tmp[80];
	int i, j;

	if (!isfinite(x)) {
		*sign = signbit(x) ? 1 : 0;
		*dp = 0;
		strcpy(buf, isnan(x) ? "nan" : "inf");
		return buf;
	}

	if ((unsigned)n - 1U > 40U) n = 40;
	sprintf(tmp, "%.*Le", n - 1, x);
	i = *sign = (tmp[0] == '-');
	for (j = 0; tmp[i] && tmp[i] != 'e' && j < (int)sizeof buf - 1; i++) {
		if (tmp[i] != '.')
			buf[j++] = tmp[i];
	}
	buf[j] = 0;
	*dp = tmp[i] == 'e' ? atoi(tmp + i + 1) + 1 : 0;
	return buf;
}

char *qfcvt(long double x, int n, int *dp, int *sign)
{
	static char zeros[] = "0000000000000000000000000000000000000000";
	char tmp[1500];
	int i, lz, len;

	if (!isfinite(x))
		return qecvt(x, 6, dp, sign);

	if ((unsigned)n > 1400U) n = 1400;
	len = snprintf(tmp, sizeof tmp, "%.*Lf", n, x);
	if (len < 0 || len >= (int)sizeof tmp)
		return qecvt(x, 40, dp, sign);

	i = (tmp[0] == '-');
	if (tmp[i] == '0')
		lz = tmp[i + 1] == '.' ? (int)strspn(tmp + i + 2, "0") : 0;
	else
		lz = -(int)strcspn(tmp + i, ".");

	if (n <= lz) {
		*sign = i;
		*dp = 1;
		if (n > 40) n = 40;
		return zeros + 40 - n;
	}

	return qecvt(x, n - lz, dp, sign);
}

char *qgcvt(long double x, int n, char *buf)
{
	sprintf(buf, "%.*Lg", n, x);
	return buf;
}
