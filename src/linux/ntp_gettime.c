#include <sys/timex.h>
#include <errno.h>

static int query_ntptimeval(struct ntptimeval *ntv, int with_tai)
{
	struct timex tx = { 0 };
	int ret = adjtimex(&tx);
	if (ret < 0)
		return ret;
	if (!ntv) {
		errno = EFAULT;
		return -1;
	}
	ntv->time = tx.time;
	ntv->maxerror = tx.maxerror;
	ntv->esterror = tx.esterror;
	if (with_tai)
		ntv->tai = tx.tai;
	return ret;
}

int ntp_gettime(struct ntptimeval *ntv)
{
	return query_ntptimeval(ntv, 0);
}

int ntp_gettimex(struct ntptimeval *ntv)
{
	return query_ntptimeval(ntv, 1);
}

int ntp_adjtime(struct timex *tx)
{
	return adjtimex(tx);
}
