#ifndef NETDB_ENT_H
#define NETDB_ENT_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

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
		if (*p)
			*p++ = 0;
		else {
			last_end = p + 1;
			break;
		}
		last_end = p;
	}
	*end_off = (size_t)(last_end - line);
	return ntok;
}

static inline char *netdb_next_tok(char *line, size_t end_off, size_t *pos)
{
	char *tok;
	while (*pos < end_off && line[*pos] == 0)
		(*pos)++;
	if (*pos >= end_off)
		return 0;
	tok = line + *pos;
	*pos += strlen(tok) + 1;
	return tok;
}

static inline int netdb_buf_fits(char *buf, size_t buflen, size_t ptr_count,
	size_t extra_bytes, size_t *align_out)
{
	size_t align = -(uintptr_t)buf & (sizeof(char *) - 1);
	size_t rem;

	if (buflen < align)
		return 0;
	rem = buflen - align;
	if (ptr_count > rem / sizeof(char *))
		return 0;
	rem -= ptr_count * sizeof(char *);
	if (extra_bytes > rem)
		return 0;
	*align_out = align;
	return 1;
}

#endif
