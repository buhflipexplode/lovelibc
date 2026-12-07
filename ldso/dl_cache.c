#include "dynlink_impl.h"

/* /etc/ld.so.cache binary format layout constants:
 *   - Legacy 1.7.0 format: 16-byte header + N * 12-byte entries + string table.
 *   - New 1.1 format (standalone or 8-byte-aligned after legacy table):
 *     48-byte header + N * 24-byte entries + string table (offsets relative to
 *     the start of the 1.1 header). */
#define LDCACHE_OLD_HDR_SIZE 16
#define LDCACHE_OLD_ENT_SIZE 12
#define LDCACHE_OLD_NLIBS_OFF 12

#define LDCACHE_NEW_HDR_SIZE 48
#define LDCACHE_NEW_ENT_SIZE 24
#define LDCACHE_NEW_NLIBS_OFF 20
#define LDCACHE_NEW_FLAGS_OFF 28
#define LDCACHE_NEW_ALIGN_MASK 7U

#define LDCACHE_END_MASK 3U
#define LDCACHE_END_INVALID 1U
#define LDCACHE_END_LE 2U
#define LDCACHE_END_BE 3U

#define LDCACHE_TYPE_MASK 0xffU
#define LDCACHE_FLAG_ELF 1U
#define LDCACHE_FLAG_ELF_LIBC6 3U
#define LDCACHE_ARCH_MASK 0xff00U

/* Bit 62 in the 64-bit hwcap field marks ISA-extension subtable entries that
 * cannot be matched via a plain AT_HWCAP bitmask test. */
#define LDCACHE_HWCAP_ISA_EXT (1ULL << 62)

/* 20-byte magic header for 1.1-format ld.so.cache sections. */
static const unsigned char ldcache_magic_new[20] = {
	0x67, 0x6c, 0x69, 0x62, 0x63, 0x2d, 0x6c, 0x64, 0x2e, 0x73,
	0x6f, 0x2e, 0x63, 0x61, 0x63, 0x68, 0x65, 0x31, 0x2e, 0x31
};
#define LDCACHE_OLD_MAGIC "ld.so-1.7.0"
#define LDCACHE_OLD_MAGIC_LEN (sizeof(LDCACHE_OLD_MAGIC) - 1)

static struct {
	const unsigned char *map;
	size_t size;
	dev_t dev;
	ino_t ino;
	time_t mtime_sec;
	long mtime_nsec;
	int valid;
	int is_new;
	size_t table_off;
	size_t str_base;
	size_t str_origin;
	uint32_t nlibs;
} ldcache;

static uint32_t ldcache_u32(const unsigned char *p)
{
	uint32_t v;
	memcpy(&v, p, sizeof v);
	return v;
}

static uint64_t ldcache_u64(const unsigned char *p)
{
	uint64_t v;
	memcpy(&v, p, sizeof v);
	return v;
}

static int ldcache_validate_new(const unsigned char *base, size_t fsz, size_t new_off)
{
	if (new_off > fsz || fsz - new_off < LDCACHE_NEW_HDR_SIZE)
		return 0;
	if (memcmp(base + new_off, ldcache_magic_new, sizeof ldcache_magic_new) != 0)
		return 0;

	unsigned end_bits = base[new_off + LDCACHE_NEW_FLAGS_OFF] & LDCACHE_END_MASK;
	if (end_bits == LDCACHE_END_INVALID)
		return 0;
#if __BYTE_ORDER == __LITTLE_ENDIAN
	if (end_bits == LDCACHE_END_BE)
		return 0;
#elif __BYTE_ORDER == __BIG_ENDIAN
	if (end_bits == LDCACHE_END_LE)
		return 0;
#endif

	uint32_t nlibs = ldcache_u32(base + new_off + LDCACHE_NEW_NLIBS_OFF);
	if ((fsz - (new_off + LDCACHE_NEW_HDR_SIZE)) / LDCACHE_NEW_ENT_SIZE < nlibs)
		return 0;

	ldcache.is_new = 1;
	ldcache.table_off = new_off + LDCACHE_NEW_HDR_SIZE;
	ldcache.str_base = ldcache.table_off + (size_t)nlibs * LDCACHE_NEW_ENT_SIZE;
	ldcache.str_origin = new_off;
	ldcache.nlibs = nlibs;
	ldcache.valid = 1;
	return 1;
}

static void ldcache_reset(void)
{
	if (ldcache.map)
		munmap((void *)ldcache.map, ldcache.size);
	memset(&ldcache, 0, sizeof ldcache);
}

static int ldcache_refresh(void)
{
	struct stat st, fst;
	void *m;
	size_t fsz;
	int cfd;

	if (stat("/etc/ld.so.cache", &st) < 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
		ldcache_reset();
		return 0;
	}
	if (ldcache.map && ldcache.dev == st.st_dev && ldcache.ino == st.st_ino
	    && ldcache.size == (size_t)st.st_size
	    && ldcache.mtime_sec == st.st_mtim.tv_sec
	    && ldcache.mtime_nsec == st.st_mtim.tv_nsec)
		return ldcache.valid;

	ldcache_reset();
	if ((uintmax_t)st.st_size > SIZE_MAX)
		return 0;
	cfd = open("/etc/ld.so.cache", O_RDONLY | O_CLOEXEC);
	if (cfd < 0)
		return 0;
	if (fstat(cfd, &fst) < 0 || !S_ISREG(fst.st_mode)
	    || fst.st_size <= 0 || (uintmax_t)fst.st_size > SIZE_MAX) {
		close(cfd);
		return 0;
	}
	fsz = (size_t)fst.st_size;
	m = mmap(0, fsz, PROT_READ, MAP_PRIVATE, cfd, 0);
	close(cfd);
	if (m == MAP_FAILED)
		return 0;

	ldcache.map = m;
	ldcache.size = fsz;
	ldcache.dev = fst.st_dev;
	ldcache.ino = fst.st_ino;
	ldcache.mtime_sec = fst.st_mtim.tv_sec;
	ldcache.mtime_nsec = fst.st_mtim.tv_nsec;

	if (fsz >= LDCACHE_NEW_HDR_SIZE
	    && memcmp(ldcache.map, ldcache_magic_new, sizeof ldcache_magic_new) == 0) {
		ldcache_validate_new(ldcache.map, fsz, 0);
		return ldcache.valid;
	}
	if (fsz >= LDCACHE_OLD_HDR_SIZE
	    && memcmp(ldcache.map, LDCACHE_OLD_MAGIC, LDCACHE_OLD_MAGIC_LEN) == 0) {
		uint32_t old_nlibs = ldcache_u32(ldcache.map + LDCACHE_OLD_NLIBS_OFF);
		if ((fsz - LDCACHE_OLD_HDR_SIZE) / LDCACHE_OLD_ENT_SIZE < old_nlibs)
			return 0;
		size_t old_end = LDCACHE_OLD_HDR_SIZE + (size_t)old_nlibs * LDCACHE_OLD_ENT_SIZE;
		size_t new_off = (old_end + LDCACHE_NEW_ALIGN_MASK) & ~(size_t)LDCACHE_NEW_ALIGN_MASK;
		if (ldcache_validate_new(ldcache.map, fsz, new_off))
			return 1;
		ldcache.is_new = 0;
		ldcache.table_off = LDCACHE_OLD_HDR_SIZE;
		ldcache.str_base = old_end;
		ldcache.str_origin = old_end;
		ldcache.nlibs = old_nlibs;
		ldcache.valid = 1;
		return 1;
	}
	return 0;
}

static const char *ldcache_str(uint32_t off)
{
	if ((size_t)off > ldcache.size - ldcache.str_origin)
		return 0;
	size_t abs_off = ldcache.str_origin + (size_t)off;
	if (abs_off < ldcache.str_base || abs_off >= ldcache.size)
		return 0;
	const char *s = (const char *)(ldcache.map + abs_off);
	if (!memchr(s, '\0', ldcache.size - abs_off))
		return 0;
	return s;
}

hidden int __dl_cache_open(const char *name, char *buf, size_t buf_size)
{
	if (!ldcache_refresh())
		return -1;

	uint64_t host_hwcap = (uint64_t)(unsigned long)__hwcap;
	size_t ent_stride = ldcache.is_new ? LDCACHE_NEW_ENT_SIZE : LDCACHE_OLD_ENT_SIZE;

	for (uint32_t i = 0; i < ldcache.nlibs; i++) {
		const unsigned char *ent = ldcache.map + ldcache.table_off + (size_t)i * ent_stride;
		uint32_t flags = ldcache_u32(ent);
		uint32_t key_off = ldcache_u32(ent + 4);
		uint32_t val_off = ldcache_u32(ent + 8);
		uint64_t hwcap = ldcache.is_new ? ldcache_u64(ent + 16) : 0;

		uint32_t ftype = flags & LDCACHE_TYPE_MASK;
		if (ftype != LDCACHE_FLAG_ELF && ftype != LDCACHE_FLAG_ELF_LIBC6)
			continue;
		if (LDCACHE_ARCH_FLAG >= 0 && (flags & LDCACHE_ARCH_MASK) != (uint32_t)LDCACHE_ARCH_FLAG)
			continue;
		if (hwcap != 0 && ((hwcap & LDCACHE_HWCAP_ISA_EXT) || (hwcap & ~host_hwcap) != 0))
			continue;

		const char *key = ldcache_str(key_off);
		const char *val = ldcache_str(val_off);
		if (!key || !val || strcmp(key, name) != 0)
			continue;
		size_t vlen = strlen(val);
		if (vlen >= buf_size)
			continue;
		memcpy(buf, val, vlen + 1);

		int fd = open(buf, O_RDONLY | O_CLOEXEC);
		if (fd < 0)
			continue;
		Ehdr eh;
		if (read(fd, &eh, sizeof eh) != (ssize_t)sizeof eh
		    || lseek(fd, 0, SEEK_SET) < 0
		    || !dl_ehdr_arch_ok(&eh)) {
			close(fd);
			continue;
		}
		return fd;
	}
	return -1;
}
