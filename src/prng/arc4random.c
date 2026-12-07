#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "atomic.h"
#include "libc.h"
#include "lock.h"
#include "syscall.h"

/*
 * Fast-key-erasure ChaCha20 CSPRNG (arc4random / arc4random_buf):
 *
 * 1. Forward secrecy: rs_rekey() generates 16 ChaCha20 blocks (1024 bytes),
 *    immediately promotes the first 40 bytes (32-byte key + 8-byte nonce) to
 *    become the next state, and wipes those 40 bytes from st->buf. As callers
 *    consume the remaining 984 keystream bytes, each slice is wiped via
 *    explicit_zero() so past outputs cannot be recovered from process memory.
 *
 * 2. Fork & reseed safety:
 *    - State lives on an anonymous page marked MADV_WIPEONFORK so a forked
 *      child immediately observes st->initialized == 0 and reseeds from the
 *      kernel before emitting a single byte.
 *    - As defense-in-depth (older kernels lacking MADV_WIPEONFORK or mmap
 *      fallback to BSS), rs_stir_if_needed() also compares st->pid against a
 *      direct SYS_getpid syscall on every call, plus forces a fresh kernel
 *      reseed at least once every REKEY_BASE (1.6 MB) bytes.
 *
 * 3. Fail-closed entropy acquisition: tries SYS_getrandom first; if ENOSYS,
 *    blocks once on /dev/random POLLIN until the kernel CRNG is initialized
 *    and reads from /dev/urandom, crashing rather than outputting weak bytes
 *    if kernel entropy is unavailable.
 */

enum {
	KEYSZ      = 32,
	IVSZ       = 8,
	BLOCKSZ    = 64,
	RSBUFSZ    = 16 * BLOCKSZ,
	REKEY_BASE = 1600000
};

/* ChaCha20 "expand 32-byte k" little-endian state constants. */
#define CHACHA_CONST_0 0x61707865U
#define CHACHA_CONST_1 0x3320646eU
#define CHACHA_CONST_2 0x79622d32U
#define CHACHA_CONST_3 0x6b206574U

struct arc4_state {
	volatile int lock[1];
	int initialized;
	pid_t pid;
	size_t have;
	size_t count;
	uint32_t key[8];
	uint32_t iv[2];
	unsigned char buf[RSBUFSZ];
};

typedef char arc4_state_fits_page[sizeof(struct arc4_state) <= 4096 ? 1 : -1];

static struct arc4_state *volatile arc4_state_ptr;
static struct arc4_state arc4_fallback_state;
static int arc4_dev_random_polled;

static void explicit_zero(void *p, size_t n)
{
	volatile unsigned char *vp = (volatile unsigned char *)p;
	while (n--)
		*vp++ = 0;
}

static uint32_t rotl32(uint32_t v, int c)
{
	return (v << c) | (v >> (32 - c));
}

static uint32_t load32_le(const unsigned char *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
		((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void store32_le(unsigned char *p, uint32_t v)
{
	p[0] = (unsigned char)v;
	p[1] = (unsigned char)(v >> 8);
	p[2] = (unsigned char)(v >> 16);
	p[3] = (unsigned char)(v >> 24);
}

#define QR(a, b, c, d) do { \
	a += b; d = rotl32(d ^ a, 16); \
	c += d; b = rotl32(b ^ c, 12); \
	a += b; d = rotl32(d ^ a, 8);  \
	c += d; b = rotl32(b ^ c, 7);  \
} while (0)

static void chacha20_block(const uint32_t key[8], uint64_t ctr,
	const uint32_t iv[2], unsigned char out[BLOCKSZ])
{
	uint32_t x[16], s[16];

	s[0]  = CHACHA_CONST_0;
	s[1]  = CHACHA_CONST_1;
	s[2]  = CHACHA_CONST_2;
	s[3]  = CHACHA_CONST_3;
	for (int i = 0; i < 8; i++)
		s[4 + i] = key[i];
	s[12] = (uint32_t)ctr;
	s[13] = (uint32_t)(ctr >> 32);
	s[14] = iv[0];
	s[15] = iv[1];

	for (int i = 0; i < 16; i++)
		x[i] = s[i];

	for (int i = 0; i < 10; i++) {
		QR(x[0], x[4], x[8],  x[12]);
		QR(x[1], x[5], x[9],  x[13]);
		QR(x[2], x[6], x[10], x[14]);
		QR(x[3], x[7], x[11], x[15]);
		QR(x[0], x[5], x[10], x[15]);
		QR(x[1], x[6], x[11], x[12]);
		QR(x[2], x[7], x[8],  x[13]);
		QR(x[3], x[4], x[9],  x[14]);
	}

	for (int i = 0; i < 16; i++)
		store32_le(out + i * 4, x[i] + s[i]);

	explicit_zero(x, sizeof x);
	explicit_zero(s, sizeof s);
}

static struct arc4_state *get_state(void)
{
	struct arc4_state *st = arc4_state_ptr;
	if (!st) {
		size_t pgsz = PAGE_SIZE;
		if (pgsz < sizeof(struct arc4_state))
			pgsz = 4096;
		void *p = __mmap(0, pgsz, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (p != MAP_FAILED) {
			__syscall(SYS_madvise, p, pgsz, MADV_WIPEONFORK);
			struct arc4_state *prev = a_cas_p(&arc4_state_ptr, 0, p);
			if (prev) {
				__munmap(p, pgsz);
				st = prev;
			} else {
				st = p;
			}
		} else {
			struct arc4_state *prev = a_cas_p(&arc4_state_ptr, 0,
				&arc4_fallback_state);
			st = prev ? prev : &arc4_fallback_state;
		}
	}
	return st;
}

static int get_entropy(unsigned char *buf, size_t len)
{
	size_t off = 0;
#ifdef SYS_getrandom
	while (off < len) {
		long r = __syscall(SYS_getrandom, buf + off, len - off, 0);
		if (r > 0) {
			off += (size_t)r;
			continue;
		}
		if (r == -EINTR)
			continue;
		if (r == -ENOSYS)
			break;
		return -1;
	}
	if (off == len)
		return 0;
#endif
	if (!arc4_dev_random_polled) {
		long rfd = __syscall(SYS_openat, AT_FDCWD, "/dev/random",
			O_RDONLY | O_CLOEXEC | O_NOCTTY, 0);
		if (rfd >= 0) {
			struct pollfd pfd = { (int)rfd, POLLIN, 0 };
			for (;;) {
#ifdef SYS_poll
				long pr = __syscall(SYS_poll, &pfd, 1, -1);
#else
				long pr = __syscall(SYS_ppoll, &pfd, 1, 0, 0,
					_NSIG / 8);
#endif
				if (pr >= 0 || pr != -EINTR)
					break;
			}
			__syscall(SYS_close, (int)rfd);
		}
		arc4_dev_random_polled = 1;
	}

	long fd = __syscall(SYS_openat, AT_FDCWD, "/dev/urandom",
		O_RDONLY | O_CLOEXEC | O_NOCTTY, 0);
	if (fd < 0)
		return -1;

	off = 0;
	while (off < len) {
		long r = __syscall(SYS_read, (int)fd, buf + off, len - off);
		if (r > 0) {
			off += (size_t)r;
			continue;
		}
		if (r == -EINTR)
			continue;
		__syscall(SYS_close, (int)fd);
		return -1;
	}
	__syscall(SYS_close, (int)fd);
	return 0;
}

static void load_key_iv(struct arc4_state *st, const unsigned char src[KEYSZ + IVSZ])
{
	for (size_t i = 0; i < 8; i++)
		st->key[i] = load32_le(src + i * 4);
	for (size_t i = 0; i < 2; i++)
		st->iv[i] = load32_le(src + KEYSZ + i * 4);
}

static void rs_rekey(struct arc4_state *st, const unsigned char *dat, size_t datlen)
{
	for (size_t i = 0; i < RSBUFSZ / BLOCKSZ; i++)
		chacha20_block(st->key, (uint64_t)i, st->iv, st->buf + i * BLOCKSZ);

	if (dat) {
		size_t n = datlen < KEYSZ + IVSZ ? datlen : KEYSZ + IVSZ;
		for (size_t i = 0; i < n; i++)
			st->buf[i] ^= dat[i];
	}

	load_key_iv(st, st->buf);
	explicit_zero(st->buf, KEYSZ + IVSZ);
	st->have = RSBUFSZ - KEYSZ - IVSZ;
}

static void rs_stir(struct arc4_state *st, pid_t cur_pid)
{
	unsigned char seed[KEYSZ + IVSZ];

	if (get_entropy(seed, sizeof seed) < 0)
		a_crash();

	if (!st->initialized || st->pid != cur_pid) {
		explicit_zero(st->key, sizeof st->key);
		explicit_zero(st->iv, sizeof st->iv);
		explicit_zero(st->buf, sizeof st->buf);
		st->have = 0;
		load_key_iv(st, seed);
		rs_rekey(st, 0, 0);
	} else {
		rs_rekey(st, seed, sizeof seed);
	}

	explicit_zero(seed, sizeof seed);
	st->pid = cur_pid;
	st->initialized = 1;
	st->count = REKEY_BASE;
}

static void rs_stir_if_needed(struct arc4_state *st, size_t len)
{
	pid_t cur_pid = (pid_t)__syscall(SYS_getpid);

	if (!st->initialized || st->pid != cur_pid || st->count <= len)
		rs_stir(st, cur_pid);

	st->count = (st->count <= len) ? 0 : (st->count - len);
}

void arc4random_buf(void *buf, size_t n)
{
	unsigned char *out = (unsigned char *)buf;

	if (!n)
		return;

	int saved_errno = errno;
	struct arc4_state *st = get_state();
	LOCK(st->lock);
	rs_stir_if_needed(st, n);

	while (n > 0) {
		if (st->have > 0) {
			size_t m = n < st->have ? n : st->have;
			size_t off = RSBUFSZ - st->have;
			memcpy(out, st->buf + off, m);
			explicit_zero(st->buf + off, m);
			out += m;
			n -= m;
			st->have -= m;
		}
		if (st->have == 0)
			rs_rekey(st, 0, 0);
	}

	UNLOCK(st->lock);
	errno = saved_errno;
}

uint32_t arc4random(void)
{
	uint32_t val;
	arc4random_buf(&val, sizeof val);
	return val;
}
