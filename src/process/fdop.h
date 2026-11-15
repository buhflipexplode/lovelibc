#include <spawn.h>

#define FDOP_CLOSE 1
#define FDOP_DUP2 2
#define FDOP_OPEN 3
#define FDOP_CHDIR 4
#define FDOP_FCHDIR 5
#define FDOP_CLOSEFROM 6

struct fdop {
	struct fdop *next, *prev;
	int cmd, fd, srcfd, oflag;
	mode_t mode;
	char path[];
};

hidden int __posix_spawnx(pid_t *restrict, int *restrict,
	const char *restrict, const posix_spawn_file_actions_t *restrict,
	const posix_spawnattr_t *restrict,
	char *const [restrict], char *const [restrict]);

#define malloc __libc_malloc
#define calloc __libc_calloc
#define realloc undef
#define free __libc_free
