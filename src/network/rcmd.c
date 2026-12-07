#define _GNU_SOURCE
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void close_keep_errno(int fd)
{
	if (fd < 0)
		return;
	int saved = errno;
	close(fd);
	errno = saved;
}

static int rcmd_resv_socket(sa_family_t af, int *portp)
{
	union {
		struct sockaddr sa;
		struct sockaddr_in sin;
		struct sockaddr_in6 sin6;
	} u;
	socklen_t len;

	if (af == AF_INET) {
		len = sizeof u.sin;
	} else if (af == AF_INET6) {
		len = sizeof u.sin6;
	} else {
		errno = EAFNOSUPPORT;
		return -1;
	}

	int s = socket(af, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (s < 0)
		return -1;

	for (int port = IPPORT_RESERVED - 1; port >= IPPORT_RESERVED / 2; port--) {
		memset(&u, 0, sizeof u);
		u.sa.sa_family = af;
		if (af == AF_INET)
			u.sin.sin_port = htons((uint16_t)port);
		else
			u.sin6.sin6_port = htons((uint16_t)port);
		if (bind(s, &u.sa, len) == 0) {
			if (portp)
				*portp = port;
			return s;
		}
		if (errno != EADDRINUSE) {
			close_keep_errno(s);
			return -1;
		}
	}

	close(s);
	errno = EAGAIN;
	return -1;
}

static int write_all(int fd, const void *buf, size_t len)
{
	const char *p = buf;
	while (len > 0) {
		ssize_t n = write(fd, p, len);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		p += n;
		len -= (size_t)n;
	}
	return 0;
}

int rcmd_af(char **ahost, unsigned short inport, const char *locuser,
	const char *remuser, const char *cmd, int *fd2p, sa_family_t af)
{
	static char canon_buf[NI_MAXHOST];
	struct addrinfo hints = {
		.ai_family = af,
		.ai_socktype = SOCK_STREAM,
		.ai_flags = AI_CANONNAME,
	};
	struct addrinfo *res = 0;

	if (!ahost || !*ahost || !locuser || !remuser || !cmd) {
		errno = EINVAL;
		return -1;
	}

	if (getaddrinfo(*ahost, 0, &hints, &res) != 0 || !res) {
		errno = ENOENT;
		return -1;
	}

	if (res->ai_canonname && strlen(res->ai_canonname) < sizeof canon_buf) {
		strcpy(canon_buf, res->ai_canonname);
		*ahost = canon_buf;
	}

	for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
		int s = -1, s2 = -1, s3 = -1;
		int lport = 0;

		if (ai->ai_family == AF_INET)
			((struct sockaddr_in *)ai->ai_addr)->sin_port = inport;
		else if (ai->ai_family == AF_INET6)
			((struct sockaddr_in6 *)ai->ai_addr)->sin6_port = inport;
		else
			continue;

		s = rcmd_resv_socket((sa_family_t)ai->ai_family, 0);
		if (s < 0)
			continue;
		if (connect(s, ai->ai_addr, ai->ai_addrlen) < 0) {
			close_keep_errno(s);
			continue;
		}

		if (fd2p) {
			char pbuf[16];
			s2 = rcmd_resv_socket((sa_family_t)ai->ai_family, &lport);
			if (s2 < 0 || listen(s2, 1) < 0) {
				close_keep_errno(s2);
				close_keep_errno(s);
				break;
			}
			snprintf(pbuf, sizeof pbuf, "%d", lport);
			if (write_all(s, pbuf, strlen(pbuf) + 1) < 0) {
				close_keep_errno(s2);
				close_keep_errno(s);
				break;
			}
			s3 = accept(s2, 0, 0);
			close_keep_errno(s2);
			if (s3 < 0) {
				close_keep_errno(s);
				break;
			}
			*fd2p = s3;
		} else if (write_all(s, "0", 2) < 0) {
			close_keep_errno(s);
			break;
		}

		if (write_all(s, locuser, strlen(locuser) + 1) < 0 ||
		    write_all(s, remuser, strlen(remuser) + 1) < 0 ||
		    write_all(s, cmd, strlen(cmd) + 1) < 0) {
			close_keep_errno(s3);
			close_keep_errno(s);
			break;
		}

		unsigned char status;
		ssize_t n;
		do {
			n = read(s, &status, 1);
		} while (n < 0 && errno == EINTR);

		if (n != 1 || status != 0) {
			close_keep_errno(s3);
			close_keep_errno(s);
			if (n == 1)
				errno = EACCES;
			else if (n == 0)
				errno = ECONNRESET;
			break;
		}

		freeaddrinfo(res);
		return s;
	}

	freeaddrinfo(res);
	return -1;
}

int rcmd(char **ahost, unsigned short inport, const char *locuser,
	const char *remuser, const char *cmd, int *fd2p)
{
	return rcmd_af(ahost, inport, locuser, remuser, cmd, fd2p, AF_UNSPEC);
}
