#ifndef _SYS_LANDLOCK_H
#define _SYS_LANDLOCK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_size_t
#define __NEED_int32_t
#define __NEED_uint32_t
#define __NEED_uint64_t

#include <bits/alltypes.h>

#if defined(__has_include)
#if __has_include(<linux/landlock.h>)
#include <linux/landlock.h>
#endif
#endif

#ifndef _LINUX_LANDLOCK_H
#define _LINUX_LANDLOCK_H

struct landlock_ruleset_attr {
	uint64_t handled_access_fs;
	uint64_t handled_access_net;
	uint64_t scoped;
};

#define LANDLOCK_CREATE_RULESET_VERSION (1U << 0)
#define LANDLOCK_CREATE_RULESET_ERRATA  (1U << 1)

#define LANDLOCK_ADD_RULE_QUIET (1U << 0)

#define LANDLOCK_RESTRICT_SELF_LOG_SAME_EXEC_OFF  (1U << 0)
#define LANDLOCK_RESTRICT_SELF_LOG_NEW_EXEC_ON    (1U << 1)
#define LANDLOCK_RESTRICT_SELF_LOG_SUBDOMAINS_OFF (1U << 2)
#define LANDLOCK_RESTRICT_SELF_TSYNC              (1U << 3)
#define LANDLOCK_RESTRICT_SELF_NO_NEW_PRIVS       (1U << 4)

enum landlock_rule_type {
	LANDLOCK_RULE_PATH_BENEATH = 1,
	LANDLOCK_RULE_NET_PORT = 2
};

struct landlock_path_beneath_attr {
	uint64_t allowed_access;
	int32_t parent_fd;
} __attribute__((__packed__));

struct landlock_net_port_attr {
	uint64_t allowed_access;
	uint64_t port;
};

#define LANDLOCK_ACCESS_FS_EXECUTE      ((uint64_t)1 << 0)
#define LANDLOCK_ACCESS_FS_WRITE_FILE   ((uint64_t)1 << 1)
#define LANDLOCK_ACCESS_FS_READ_FILE    ((uint64_t)1 << 2)
#define LANDLOCK_ACCESS_FS_READ_DIR     ((uint64_t)1 << 3)
#define LANDLOCK_ACCESS_FS_REMOVE_DIR   ((uint64_t)1 << 4)
#define LANDLOCK_ACCESS_FS_REMOVE_FILE  ((uint64_t)1 << 5)
#define LANDLOCK_ACCESS_FS_MAKE_CHAR    ((uint64_t)1 << 6)
#define LANDLOCK_ACCESS_FS_MAKE_DIR     ((uint64_t)1 << 7)
#define LANDLOCK_ACCESS_FS_MAKE_REG     ((uint64_t)1 << 8)
#define LANDLOCK_ACCESS_FS_MAKE_SOCK    ((uint64_t)1 << 9)
#define LANDLOCK_ACCESS_FS_MAKE_FIFO    ((uint64_t)1 << 10)
#define LANDLOCK_ACCESS_FS_MAKE_BLOCK   ((uint64_t)1 << 11)
#define LANDLOCK_ACCESS_FS_MAKE_SYM     ((uint64_t)1 << 12)
#define LANDLOCK_ACCESS_FS_REFER        ((uint64_t)1 << 13)
#define LANDLOCK_ACCESS_FS_TRUNCATE     ((uint64_t)1 << 14)
#define LANDLOCK_ACCESS_FS_IOCTL_DEV    ((uint64_t)1 << 15)
#define LANDLOCK_ACCESS_FS_RESOLVE_UNIX ((uint64_t)1 << 16)

#define LANDLOCK_ACCESS_NET_BIND_TCP         ((uint64_t)1 << 0)
#define LANDLOCK_ACCESS_NET_CONNECT_TCP      ((uint64_t)1 << 1)
#define LANDLOCK_ACCESS_NET_BIND_UDP         ((uint64_t)1 << 2)
#define LANDLOCK_ACCESS_NET_CONNECT_SEND_UDP ((uint64_t)1 << 3)

#define LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET ((uint64_t)1 << 0)
#define LANDLOCK_SCOPE_SIGNAL               ((uint64_t)1 << 1)

#endif

int landlock_create_ruleset(const struct landlock_ruleset_attr *, size_t, uint32_t);
int landlock_add_rule(int, enum landlock_rule_type, const void *, uint32_t);
int landlock_restrict_self(int, uint32_t);

#ifdef __cplusplus
}
#endif

#endif
