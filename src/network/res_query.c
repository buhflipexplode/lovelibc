#define _BSD_SOURCE
#include <errno.h>
#include <netdb.h>
#include <resolv.h>
#include <string.h>

enum {
	DNS_HDR_LEN        = 12,
	DNS_RCODE_MASK     = 0x0f,
	DNS_RCODE_NOERROR  = 0,
	DNS_RCODE_SERVFAIL = 2,
	DNS_RCODE_NXDOMAIN = 3,
	DNS_QUERY_BUFSZ    = 280
};

static int eval_dns_reply(int r, const unsigned char *dest, int *h_err_out)
{
	if (r < DNS_HDR_LEN) {
		*h_err_out = TRY_AGAIN;
		return -1;
	}
	int rcode = dest[3] & DNS_RCODE_MASK;
	int ancount = ((int)dest[6] << 8) | dest[7];
	if (rcode == DNS_RCODE_NXDOMAIN) {
		*h_err_out = HOST_NOT_FOUND;
		return -1;
	}
	if (rcode == DNS_RCODE_SERVFAIL) {
		*h_err_out = TRY_AGAIN;
		return -1;
	}
	if (rcode != DNS_RCODE_NOERROR) {
		*h_err_out = NO_RECOVERY;
		return -1;
	}
	if (ancount == 0) {
		*h_err_out = NO_DATA;
		return -1;
	}
	return r;
}

static int ensure_res_init(res_state statp)
{
	if (statp->options & RES_INIT)
		return 0;
	if (res_ninit(statp) < 0) {
		statp->res_h_errno = NO_RECOVERY;
		h_errno = NO_RECOVERY;
		return -1;
	}
	return 0;
}

static void record_search_err(int herr, int *got_nodata, int *got_tryagain)
{
	if (herr == NO_DATA)
		*got_nodata = 1;
	else if (herr == TRY_AGAIN)
		*got_tryagain = 1;
}

int res_query(const char *name, int class, int type, unsigned char *dest, int len)
{
	unsigned char q[DNS_QUERY_BUFSZ];
	int herr = 0;
	int ql = __res_mkquery(0, name, class, type, 0, 0, 0, q, sizeof q);
	if (ql < 0)
		return ql;
	int r = __res_send(q, ql, dest, len);
	r = eval_dns_reply(r, dest, &herr);
	if (r < 0)
		h_errno = herr;
	return r;
}

weak_alias(res_query, res_search);
weak_alias(res_query, __res_search);
weak_alias(res_query, __res_query);

int res_nquery(res_state statp, const char *dname, int class, int type,
	unsigned char *answer, int anslen)
{
	unsigned char q[DNS_QUERY_BUFSZ];
	int herr = 0;

	if (!statp) {
		errno = EINVAL;
		return -1;
	}
	if (ensure_res_init(statp) < 0)
		return -1;

	int ql = res_nmkquery(statp, 0, dname, class, type, 0, 0, 0, q, sizeof q);
	if (ql < 0) {
		statp->res_h_errno = NO_RECOVERY;
		h_errno = NO_RECOVERY;
		return -1;
	}
	int r = res_nsend(statp, q, ql, answer, anslen);
	r = eval_dns_reply(r, answer, &herr);
	if (r < 0) {
		statp->res_h_errno = herr;
		h_errno = herr;
	}
	return r;
}

int res_nsearch(res_state statp, const char *dname, int class, int type,
	unsigned char *answer, int anslen)
{
	const char *p;
	int dots = 0, r;
	int tried_as_is = 0, saved_herr = HOST_NOT_FOUND, got_nodata = 0, got_tryagain = 0;

	if (!statp || !dname) {
		if (statp)
			statp->res_h_errno = NO_RECOVERY;
		errno = EINVAL;
		return -1;
	}
	if (ensure_res_init(statp) < 0)
		return -1;

	for (p = dname; *p; p++) {
		if (*p == '.')
			dots++;
	}
	if (p > dname && p[-1] == '.')
		return res_nquerydomain(statp, dname, 0, class, type, answer, anslen);

	if (dots >= (int)statp->ndots) {
		r = res_nquerydomain(statp, dname, 0, class, type, answer, anslen);
		if (r >= 0)
			return r;
		tried_as_is = 1;
		saved_herr = statp->res_h_errno;
		record_search_err(saved_herr, &got_nodata, &got_tryagain);
	}

	if ((dots == 0 && (statp->options & RES_DEFNAMES)) ||
	    (dots > 0 && (statp->options & RES_DNSRCH))) {
		int any = 0;
		for (int i = 0; i < MAXDNSRCH && statp->dnsrch[i]; i++) {
			any = 1;
			r = res_nquerydomain(statp, dname, statp->dnsrch[i],
				class, type, answer, anslen);
			if (r >= 0)
				return r;
			record_search_err(statp->res_h_errno, &got_nodata, &got_tryagain);
			if (!(statp->options & RES_DNSRCH))
				break;
		}
		if (!any && statp->defdname[0]) {
			r = res_nquerydomain(statp, dname, statp->defdname,
				class, type, answer, anslen);
			if (r >= 0)
				return r;
			record_search_err(statp->res_h_errno, &got_nodata, &got_tryagain);
		}
	}

	if (!tried_as_is && (dots > 0 || !(statp->options & RES_NOTLDQUERY))) {
		r = res_nquerydomain(statp, dname, 0, class, type, answer, anslen);
		if (r >= 0)
			return r;
		saved_herr = statp->res_h_errno;
		record_search_err(saved_herr, &got_nodata, &got_tryagain);
	}

	if (got_nodata)
		saved_herr = NO_DATA;
	else if (got_tryagain)
		saved_herr = TRY_AGAIN;
	statp->res_h_errno = saved_herr;
	h_errno = saved_herr;
	return -1;
}

weak_alias(res_nquery, __res_nquery);
weak_alias(res_nsearch, __res_nsearch);
