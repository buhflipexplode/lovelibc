#include <sys/timex.h>
#include <errno.h>

int ntp_gettime(struct ntptimeval *ntv)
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
	return ret;
}

int ntp_gettimex(struct ntptimeval *ntv)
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
	ntv->tai = tx.tai;
	return ret;
}

int ntp_adjtime(struct timex *tx)
{
	return adjtimex(tx);
}
