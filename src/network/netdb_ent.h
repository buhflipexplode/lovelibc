#ifndef NETDB_ENT_H
#define NETDB_ENT_H

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Shared line-splitting, alias-packing, and stream-cursor helpers for flat
 * whitespace/comment-delimited database files (/etc/hosts, /etc/networks,
 * /etc/protocols, /etc/rpc, /etc/services).
 *
 * When a *_r() enumeration call fails with ERANGE because the caller's buffer
 * was too small, netdb_reader retains the already-read and NUL-split line
 * (valid == 1) so the caller can retry with a larger buffer without skipping
 * an entry or requiring seekable streams.
 */

#define NETDB_INIT_LEG_CAP 256

struct netdb_reader {
	FILE *fp;
	char *line;
	size_t cap;
	size_t ntok;
	size_t end_off;
	int valid;
};

static inline void netdb_reader_reset(struct netdb_reader *r, int close_stream)
{
	if (close_stream) {
		if (r->fp)
			fclose(r->fp);
		r->fp = 0;
	} else if (r->fp) {
		rewind(r->fp);
	}
	free(r->line);
	r->line = 0;
	r->cap = 0;
	r->ntok = 0;
	r->end_off = 0;
	r->valid = 0;
}

static inline size_t netdb_split_line(char *line, size_t *end_off)
{
	char *p = line;
	size_t ntok = 0;
	char *last_end = line;

	while (*p) {
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
			*p++ = 0;
		if (!*p || *p == '#') {
			*p = 0;
			break;
		}
		ntok++;
		while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != '#')
			p++;
		if (*p == '#') {
			*p = 0;
			last_end = p + 1;
			break;
		}
		if (*p) {
			*p++ = 0;
			last_end = p;
		} else {
			last_end = p + 1;
			break;
		}
	}
	*end_off = (size_t)(last_end - line);
	return ntok;
}

static inline char *netdb_next_tok(char *line, size_t end_off, size_t *pos)
{
	while (*pos < end_off && line[*pos] == 0)
		(*pos)++;
	if (*pos >= end_off)
		return 0;
	char *tok = line + *pos;
	*pos += strlen(tok) + 1;
	return tok;
}

static inline int netdb_buf_fits(char *buf, size_t buflen, size_t ptr_count,
                                 size_t extra_bytes, size_t *align_out)
{
	size_t align = -(uintptr_t)buf & (sizeof(char *) - 1);
	if (buflen < align)
		return 0;
	size_t rem = buflen - align;
	if (ptr_count > rem / sizeof(char *))
		return 0;
	rem -= ptr_count * sizeof(char *);
	if (extra_bytes > rem)
		return 0;
	*align_out = align;
	return 1;
}

static inline size_t netdb_alias_bytes(char *line, size_t end_off, size_t pos, size_t nalias)
{
	size_t bytes = 0;
	for (size_t i = 0; i < nalias; i++) {
		char *a = netdb_next_tok(line, end_off, &pos);
		if (a)
			bytes += strlen(a) + 1;
	}
	return bytes;
}

static inline char *netdb_copy_aliases(char *line, size_t end_off, size_t *pos,
                                       size_t nalias, char **aliases, char *dst)
{
	for (size_t i = 0; i < nalias; i++) {
		char *a = netdb_next_tok(line, end_off, pos);
		size_t al = strlen(a) + 1;
		aliases[i] = dst;
		memcpy(dst, a, al);
		dst += al;
	}
	aliases[nalias] = 0;
	return dst;
}

static inline int netdb_line_has_name(char *line, size_t ntok, size_t end_off,
                                      size_t alias_pos, const char *primary,
                                      const char *query)
{
	if (!strcmp(primary, query))
		return 1;
	for (size_t i = 2; i < ntok; i++) {
		char *a = netdb_next_tok(line, end_off, &alias_pos);
		if (a && !strcmp(a, query))
			return 1;
	}
	return 0;
}

static inline int netdb_parse_nonneg_int(const char *s, int *out)
{
	char *end;
	long v;
	if (!s || *s < '0' || *s > '9')
		return 0;
	errno = 0;
	v = strtol(s, &end, 10);
	if (errno || end == s || *end != 0 || v < 0 || v > INT_MAX)
		return 0;
	*out = (int)v;
	return 1;
}

static inline int netdb_ensure_buf(char **buf, size_t *cap, int grow)
{
	if (!*buf) {
		*buf = malloc(NETDB_INIT_LEG_CAP);
		if (!*buf) {
			*cap = 0;
			return -1;
		}
		*cap = NETDB_INIT_LEG_CAP;
		return 0;
	}
	if (!grow)
		return 0;
	if (*cap > SIZE_MAX / 2)
		return -1;
	char *nb = realloc(*buf, (*cap) * 2);
	if (!nb)
		return -1;
	*buf = nb;
	*cap *= 2;
	return 0;
}

#endif
