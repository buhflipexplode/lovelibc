#include <errno.h>
#include <resolv.h>
#include <string.h>
#include <time.h>

static int mkquery_common(int op, const char *dname, int class, int type,
	unsigned char *buf, int buflen, int id, int rd, int ad)
{
	int i, j;
	unsigned char q[280];
	size_t l = dname ? strnlen(dname, 255) : 0;
	int n;

	if (!dname)
		return -1;
	if (l && dname[l-1]=='.') l--;
	if (l && dname[l-1]=='.') return -1;
	n = 17+l+!!l;
	if (l>253 || buflen<n || (unsigned)op>15u || (unsigned)class>255u || (unsigned)type>255u)
		return -1;

	memset(q, 0, n);
	q[0] = (unsigned char)(id >> 8);
	q[1] = (unsigned char)id;
	q[2] = (unsigned char)(op * 8 + (rd ? 1 : 0));
	q[3] = (unsigned char)(ad ? 32 : 0);
	q[5] = 1;
	memcpy((char *)q+13, dname, l);
	for (i=13; q[i]; i=j+1) {
		for (j=i; q[j] && q[j] != '.'; j++);
		if (j-i-1u > 62u) return -1;
		q[i-1] = (unsigned char)(j-i);
	}
	q[i+1] = (unsigned char)type;
	q[i+3] = (unsigned char)class;

	memcpy(buf, q, n);
	return n;
}

int __res_mkquery(int op, const char *dname, int class, int type,
	const unsigned char *data, int datalen,
	const unsigned char *newrr, unsigned char *buf, int buflen)
{
	struct timespec ts;
	int id;

	(void)data;
	(void)datalen;
	(void)newrr;
	clock_gettime(CLOCK_REALTIME, &ts);
	id = (int)((ts.tv_nsec + ts.tv_nsec / 65536UL) & 0xffff);
	return mkquery_common(op, dname, class, type, buf, buflen, id, 1, 1);
}

int res_nmkquery(res_state statp, int op, const char *dname, int class, int type,
	const unsigned char *data, int datalen,
	const unsigned char *newrr, unsigned char *buf, int buflen)
{
	int id;

	(void)data;
	(void)datalen;
	(void)newrr;
	if (!statp || !buf) {
		errno = EINVAL;
		return -1;
	}
	id = (int)(++statp->id);
	return mkquery_common(op, dname, class, type, buf, buflen, id,
		(statp->options & RES_RECURSE) != 0,
		(statp->options & RES_TRUSTAD) != 0);
}

weak_alias(__res_mkquery, res_mkquery);
weak_alias(res_nmkquery, __res_nmkquery);
