#ifndef _NSS_H
#define _NSS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>
#include <netdb.h>
#include <stddef.h>
#include <stdint.h>

enum nss_status {
	NSS_STATUS_TRYAGAIN = -2,
	NSS_STATUS_UNAVAIL = -1,
	NSS_STATUS_NOTFOUND = 0,
	NSS_STATUS_SUCCESS = 1,
	NSS_STATUS_RETURN = 2
};

struct gaih_addrtuple {
	struct gaih_addrtuple *next;
	char *name;
	int family;
	uint32_t addr[4];
	uint32_t scopeid;
};

typedef enum nss_status nss_gethostbyname2_r(const char *, int,
	struct hostent *, char *, size_t, int *, int *);
typedef enum nss_status nss_gethostbyname3_r(const char *, int,
	struct hostent *, char *, size_t, int *, int *, int32_t *, char **);
typedef enum nss_status nss_gethostbyname4_r(const char *,
	struct gaih_addrtuple **, char *, size_t, int *, int *, int32_t *);

int __nss_configure_lookup(const char *, const char *);

#ifdef __cplusplus
}
#endif

#endif
