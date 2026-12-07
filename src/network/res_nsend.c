#define _BSD_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <resolv.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "syscall.h"

enum {
	DNS_HDR_LEN    = 12,
	DNS_TC_FLAG    = 0x02,
	DNS_PORT       = 53,
	MIN_TIMEOUT_MS = 100,
	UDP_RECV_SCRATCH = 4096
};

struct ns_ep {
	union {
		struct sockaddr sa;
		struct sockaddr_in sin;
		struct sockaddr_in6 sin6;
	} u;
	socklen_t sl;
	int family;
};

static void close_fd_cleanup(void *arg)
{
	int fd = *(int *)arg;
	if (fd >= 0)
		__syscall(SYS_close, fd);
}

static unsigned long now_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
		clock_gettime(CLOCK_REALTIME, &ts);
	return (unsigned long)ts.tv_sec * 1000UL + (unsigned long)(ts.tv_nsec / 1000000L);
}

static int poll_until_deadline(int fd, short events, unsigned long deadline)
{
	unsigned long t = now_ms();
	int rem = t < deadline ? (int)(deadline - t) : 0;
	struct pollfd pfd = { .fd = fd, .events = events };
	return poll(&pfd, 1, rem);
}

static int recv_exact_to(int fd, unsigned char *dst, size_t n, unsigned long deadline)
{
	size_t off = 0;
	while (off < n) {
		if (poll_until_deadline(fd, POLLIN, deadline) <= 0)
			return -1;
		ssize_t r = recv(fd, dst + off, n - off, 0);
		if (r <= 0)
			return -1;
		off += (size_t)r;
	}
	return 0;
}

/*
 * DNS-over-TCP (RFC 1035 s4.2.2): messages are prefixed with a 2-byte
 * big-endian byte length. If the reply exceeds anslen, the caller's buffer is
 * filled and any trailing payload bytes are drained before returning the full
 * wire length.
 */
static int send_tcp_one(const struct ns_ep *ep, const unsigned char *msg,
	int msglen, unsigned char *answer, int anslen, int timeout_ms)
{
	int fd = socket(ep->family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	int r = -1;
	unsigned long deadline = now_ms() + (unsigned long)timeout_ms;

	if (fd < 0)
		return -1;

	pthread_cleanup_push(close_fd_cleanup, &fd);

	int cr = connect(fd, &ep->u.sa, ep->sl);
	if (cr < 0 && errno != EINPROGRESS)
		goto out;
	if (cr < 0) {
		int soerr = 0;
		socklen_t slen = sizeof soerr;
		if (poll_until_deadline(fd, POLLOUT, deadline) <= 0)
			goto out;
		if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen) < 0 || soerr)
			goto out;
	}

	uint8_t prefix[2] = { (uint8_t)(msglen >> 8), (uint8_t)msglen };
	struct iovec iov[2] = {
		{ .iov_base = prefix, .iov_len = 2 },
		{ .iov_base = (void *)msg, .iov_len = (size_t)msglen }
	};
	struct msghdr mh = { .msg_iov = iov, .msg_iovlen = 2 };
	size_t sent = 0;
	size_t total_send = (size_t)msglen + 2;
	while (sent < total_send) {
		ssize_t w = sendmsg(fd, &mh, MSG_NOSIGNAL);
		if (w < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				if (poll_until_deadline(fd, POLLOUT, deadline) <= 0)
					goto out;
				continue;
			}
			goto out;
		}
		sent += (size_t)w;
		size_t step = (size_t)w;
		while (mh.msg_iovlen && step >= mh.msg_iov->iov_len) {
			step -= mh.msg_iov->iov_len;
			mh.msg_iov++;
			mh.msg_iovlen--;
		}
		if (mh.msg_iovlen && step) {
			mh.msg_iov->iov_base = (char *)mh.msg_iov->iov_base + step;
			mh.msg_iov->iov_len -= step;
		}
	}

	uint8_t lenbuf[2];
	if (recv_exact_to(fd, lenbuf, 2, deadline) < 0)
		goto out;
	int rlen = ((int)lenbuf[0] << 8) | lenbuf[1];
	if (rlen < DNS_HDR_LEN)
		goto out;

	int to_read = rlen < anslen ? rlen : anslen;
	if (recv_exact_to(fd, answer, (size_t)to_read, deadline) < 0)
		goto out;
	int rem_bytes = rlen - to_read;
	while (rem_bytes > 0) {
		unsigned char trash[256];
		int chunk = rem_bytes < (int)sizeof trash ? rem_bytes : (int)sizeof trash;
		if (recv_exact_to(fd, trash, (size_t)chunk, deadline) < 0)
			break;
		rem_bytes -= chunk;
	}
	r = rlen;

out:
	pthread_cleanup_pop(1);
	return r;
}

static int send_udp_one(const struct ns_ep *ep, const unsigned char *msg,
	int msglen, unsigned char *answer, int anslen, int timeout_ms, int *truncated)
{
	int fd = socket(ep->family, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	int r = -1;
	unsigned long deadline = now_ms() + (unsigned long)timeout_ms;

	*truncated = 0;
	if (fd < 0)
		return -1;

	pthread_cleanup_push(close_fd_cleanup, &fd);

	if (sendto(fd, msg, (size_t)msglen, MSG_NOSIGNAL, &ep->u.sa, ep->sl) < 0)
		goto out;

	for (;;) {
		if (poll_until_deadline(fd, POLLIN, deadline) <= 0)
			goto out;

		unsigned char rbuf[UDP_RECV_SCRATCH];
		unsigned char *dst = (size_t)anslen > sizeof rbuf ? answer : rbuf;
		size_t cap = (size_t)anslen > sizeof rbuf ? (size_t)anslen : sizeof rbuf;
		struct sockaddr_storage from;
		socklen_t flen = sizeof from;
		ssize_t n = recvfrom(fd, dst, cap, 0, (struct sockaddr *)&from, &flen);
		if (n < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				continue;
			goto out;
		}
		if (n < DNS_HDR_LEN || dst[0] != msg[0] || dst[1] != msg[1])
			continue;
		if (dst[2] & DNS_TC_FLAG)
			*truncated = 1;
		if (dst != answer)
			memcpy(answer, dst, (size_t)n < (size_t)anslen ? (size_t)n : (size_t)anslen);
		r = (int)n;
		break;
	}

out:
	pthread_cleanup_pop(1);
	return r;
}

int res_nsend(res_state statp, const unsigned char *msg, int msglen,
	unsigned char *answer, int anslen)
{
	struct ns_ep eps[MAXNS * 2];
	int nep = 0, start = 0;

	if (!statp || !msg || msglen < DNS_HDR_LEN || !answer || anslen <= 0) {
		if (statp)
			statp->res_h_errno = NO_RECOVERY;
		h_errno = NO_RECOVERY;
		errno = EINVAL;
		return -1;
	}

	if (!(statp->options & RES_INIT) && res_ninit(statp) < 0) {
		statp->res_h_errno = NO_RECOVERY;
		h_errno = NO_RECOVERY;
		return -1;
	}

	for (int i = 0; i < statp->nscount && i < MAXNS; i++) {
		eps[nep].u.sin = statp->nsaddr_list[i];
		if (!eps[nep].u.sin.sin_family)
			eps[nep].u.sin.sin_family = AF_INET;
		if (!eps[nep].u.sin.sin_port)
			eps[nep].u.sin.sin_port = htons(DNS_PORT);
		eps[nep].sl = sizeof(struct sockaddr_in);
		eps[nep].family = AF_INET;
		nep++;
	}
	for (int i = 0; i < (int)statp->_u._ext.nscount6 && i < MAXNS; i++) {
		if (!statp->_u._ext.nsaddrs[i])
			continue;
		eps[nep].u.sin6 = *statp->_u._ext.nsaddrs[i];
		if (!eps[nep].u.sin6.sin6_family)
			eps[nep].u.sin6.sin6_family = AF_INET6;
		if (!eps[nep].u.sin6.sin6_port)
			eps[nep].u.sin6.sin6_port = htons(DNS_PORT);
		eps[nep].sl = sizeof(struct sockaddr_in6);
		eps[nep].family = AF_INET6;
		nep++;
	}

	if (nep == 0) {
		statp->res_h_errno = TRY_AGAIN;
		h_errno = TRY_AGAIN;
		return -1;
	}

	if (statp->options & RES_ROTATE)
		start = (int)(statp->_u._ext.nsinit++ % (uint16_t)nep);

	int retries = statp->retry > 0 ? statp->retry : RES_DFLRETRY;
	int timeout_ms = (statp->retrans > 0 ? statp->retrans : RES_TIMEOUT) * 1000;
	if (timeout_ms < MIN_TIMEOUT_MS)
		timeout_ms = MIN_TIMEOUT_MS;

	for (int att = 0; att < retries; att++) {
		for (int i = 0; i < nep; i++) {
			const struct ns_ep *ep = &eps[(start + i) % nep];
			if (statp->options & RES_USEVC) {
				int r = send_tcp_one(ep, msg, msglen, answer, anslen, timeout_ms);
				if (r >= DNS_HDR_LEN)
					return r;
			} else {
				int trunc = 0;
				int r = send_udp_one(ep, msg, msglen, answer, anslen, timeout_ms, &trunc);
				if (r >= DNS_HDR_LEN) {
					if (trunc && !(statp->options & RES_IGNTC)) {
						int tr = send_tcp_one(ep, msg, msglen, answer, anslen, timeout_ms);
						if (tr >= DNS_HDR_LEN)
							return tr;
					}
					return r;
				}
			}
		}
	}

	statp->res_h_errno = TRY_AGAIN;
	h_errno = TRY_AGAIN;
	return -1;
}

weak_alias(res_nsend, __res_nsend);
