#include "dynlink_impl.h"

hidden unsigned __dl_debug_mask;
hidden size_t __dl_static_tls_surplus = STATIC_TLS_SURPLUS;
hidden const char *__dl_tls_surplus_note = "default";

static int ld_debug_fd = 2;

static void ld_write_all(int fd, const char *p, size_t n)
{
	while (n > 0) {
		long r = __syscall(SYS_write, fd, p, n);
		if (r == -EINTR) continue;
		if (r <= 0) break;
		p += r;
		n -= (size_t)r;
	}
}

static void ld_dbg_vfmt(int fd, const char *fmt, va_list ap)
{
	int saved_errno = errno;
	char line[512];
	long pid = __syscall(SYS_getpid);
	int pfx = snprintf(line, sizeof line, "%ld:\t", pid);
	if (pfx < 0) {
		errno = saved_errno;
		return;
	}
	size_t pos = (size_t)pfx;
	if (pos >= sizeof line - 2) pos = sizeof line - 2;
	int n = vsnprintf(line + pos, sizeof line - pos - 1, fmt, ap);
	if (n > 0) {
		pos += (size_t)n;
		if (pos > sizeof line - 1) pos = sizeof line - 1;
	}
	if (!pos || line[pos - 1] != '\n')
		line[pos++] = '\n';
	ld_write_all(fd, line, pos);
	errno = saved_errno;
}

hidden void __dl_dbg(unsigned cat, const char *fmt, ...)
{
	if (!(__dl_debug_mask & cat)) return;
	va_list ap;
	va_start(ap, fmt);
	ld_dbg_vfmt(ld_debug_fd, fmt, ap);
	va_end(ap);
}

hidden void __dl_dbg_warn(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	ld_dbg_vfmt(ld_debug_fd, fmt, ap);
	va_end(ap);
}

/* Strip privileged loader environment variables under AT_SECURE so neither
 * this process nor unprivileged children spawned later inherit them. */
hidden void __dl_scrub_secure_env(char **envp)
{
	size_t r, w = 0;
	if (!envp) return;
	for (r = 0; envp[r]; r++) {
		const char *e = envp[r];
		if (!strncmp(e, "LD_DEBUG=", 9) ||
		    !strncmp(e, "LD_DEBUG_OUTPUT=", 16) ||
		    !strncmp(e, "LD_AUDIT=", 9))
			continue;
		envp[w++] = envp[r];
	}
	envp[w] = 0;
}

static int is_dbg_sep(char c)
{
	return c == ',' || c == ':' || c == ' ' || c == '\t' || c == '\n';
}

hidden void __dl_parse_ld_debug(const char *s, const char *out_path)
{
	static const struct {
		const char *name;
		unsigned bit;
	} cats[] = {
		{ "libs",     D_LIBS },
		{ "files",    D_FILES },
		{ "symbols",  D_SYMBOLS },
		{ "bindings", D_BINDINGS },
		{ "versions", D_VERSIONS },
		{ "reloc",    D_RELOC },
		{ "scopes",   D_SCOPES },
		{ "tls",      D_TLS },
		{ "all",      D_ALL },
	};
	char bad_toks[4][48];
	size_t nbad = 0;
	int want_help = 0;
	unsigned mask = 0;

	if (!s || !*s) return;
	for (const char *p = s; *p;) {
		while (*p && is_dbg_sep(*p)) p++;
		if (!*p) break;
		const char *start = p;
		while (*p && !is_dbg_sep(*p)) p++;
		size_t len = (size_t)(p - start);
		int neg = 0;
		if (len && *start == '-') {
			neg = 1;
			start++;
			len--;
		}
		if (!len) continue;
		if (len == 4 && !memcmp(start, "help", 4)) {
			if (!neg) want_help = 1;
			continue;
		}
		unsigned bit = 0;
		for (size_t i = 0; i < countof(cats); i++) {
			if (strlen(cats[i].name) == len && !memcmp(start, cats[i].name, len)) {
				bit = cats[i].bit;
				break;
			}
		}
		if (bit) {
			if (neg) mask &= ~bit;
			else mask |= bit;
		} else if (nbad < countof(bad_toks)) {
			size_t cp = len < sizeof bad_toks[0] - 1 ? len : sizeof bad_toks[0] - 1;
			memcpy(bad_toks[nbad], start, cp);
			bad_toks[nbad][cp] = 0;
			nbad++;
		}
	}
	if (want_help) {
		static const char help_msg[] =
			"Valid options for the LD_DEBUG environment variable are:\n\n"
			"  libs        display library search paths\n"
			"  files       display progress for input file\n"
			"  symbols     display symbol table processing\n"
			"  bindings    display information about symbol binding\n"
			"  versions    display version dependencies\n"
			"  reloc       display relocation processing\n"
			"  scopes      display scope information\n"
			"  tls         display TLS layout and DTV updates\n"
			"  all         all previous options combined\n"
			"  help        display this help message and exit\n\n"
			"Prefix an option with '-' to disable it. To direct debug output\n"
			"to a file instead of stderr, set LD_DEBUG_OUTPUT=<path> (<path>.<pid>).\n";
		ld_write_all(1, help_msg, sizeof help_msg - 1);
		_exit(0);
	}
	__dl_debug_mask = mask;
	if (mask && out_path && *out_path) {
		char opath[PATH_MAX];
		long pid = __syscall(SYS_getpid);
		int n = snprintf(opath, sizeof opath, "%s.%ld", out_path, pid);
		if (n > 0 && (size_t)n < sizeof opath) {
			int fd = open(opath, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0666);
			if (fd >= 0) ld_debug_fd = fd;
		}
	}
	for (size_t i = 0; i < nbad; i++)
		__dl_dbg_warn("warning: unrecognized LD_DEBUG option '%s'; try LD_DEBUG=help", bad_toks[i]);
}

/* Parse LOVELIBC_TLS_SURPLUS (extra static TLS bytes reserved at startup so
 * dlopen'd DF_STATIC_TLS libraries such as sanitizers or graphics drivers can
 * bind initial-exec TLS relocations). Clamped to [1664, 16 MiB] and 16B-aligned. */
hidden void __dl_parse_tls_surplus(void)
{
	if (libc.secure) {
		__dl_tls_surplus_note = "ignored (AT_SECURE)";
		return;
	}
	const char *s = getenv("LOVELIBC_TLS_SURPLUS");
	if (!s || !*s) {
		__dl_tls_surplus_note = "default";
		return;
	}
	if (*s < '0' || *s > '9') {
		__dl_tls_surplus_note = "invalid (using default)";
		return;
	}
	size_t val = 0;
	int clamped_max = 0;
	for (const char *p = s; *p; p++) {
		if (*p < '0' || *p > '9') {
			__dl_tls_surplus_note = "invalid (using default)";
			return;
		}
		unsigned d = (unsigned)(*p - '0');
		if (val > (STATIC_TLS_SURPLUS_MAX - d) / 10) {
			val = STATIC_TLS_SURPLUS_MAX;
			clamped_max = 1;
		} else {
			val = val * 10 + d;
		}
	}
	if (val < STATIC_TLS_SURPLUS) {
		val = STATIC_TLS_SURPLUS;
		__dl_tls_surplus_note = "clamped-min";
	} else if (clamped_max || val > STATIC_TLS_SURPLUS_MAX) {
		val = STATIC_TLS_SURPLUS_MAX;
		__dl_tls_surplus_note = "clamped-max";
	} else {
		__dl_tls_surplus_note = "applied";
	}
	val = (val + 15) & ~(size_t)15;
	if (val > STATIC_TLS_SURPLUS_MAX) val = STATIC_TLS_SURPLUS_MAX;
	__dl_static_tls_surplus = val;
}
