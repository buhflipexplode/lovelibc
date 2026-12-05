#define _GNU_SOURCE
#include <ctype.h>
#include <limits.h>
#include <regex.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef hidden
#define hidden __attribute__((__visibility__("hidden")))
#endif

#define RE_GNU_USED_TAG    0x52454758UL
#define RE_MAX_NEST        256
#define RE_MAX_STEP        4000000U
#define RE_GNU_INPUT_LIMIT 1024000U
#define RE_GNU_MAX_INSNS   (1U << 23)
#define RE_GNU_MAX_SETS    (1U << 20)
#define RE_GNU_MAX_NSUB    (1U << 16)
#define RE_GNU_MAX_LOOPS   (1U << 16)

reg_syntax_t re_syntax_options = RE_SYNTAX_EMACS;

reg_syntax_t re_set_syntax(reg_syntax_t syntax)
{
	reg_syntax_t prev = re_syntax_options;
	re_syntax_options = syntax;
	return prev;
}

enum re_op {
	OP_END = 0,
	OP_CHAR,
	OP_ANY,
	OP_SET,
	OP_BOL,
	OP_EOL,
	OP_BEGBUF,
	OP_ENDBUF,
	OP_WORDBEG,
	OP_WORDEND,
	OP_WORDBOUND,
	OP_NOTWORDBOUND,
	OP_WORDCHAR,
	OP_NOTWORDCHAR,
	OP_SPACE,
	OP_NOTSPACE,
	OP_BACKREF,
	OP_SAVE_START,
	OP_SAVE_END,
	OP_SPLIT,
	OP_JUMP,
	OP_LOOP_PREP,
	OP_LOOP_STEP,
	OP_LOOP_END
};

struct re_insn {
	unsigned char op;
	unsigned char ch;
	int32_t target; /* relative PC offset for jumps/splits/loops */
	uint32_t id;
	int32_t a;
	int32_t b;
};

struct re_set {
	uint8_t bits[32];
};

struct re_gnu_prog {
	uintptr_t magic;
	reg_syntax_t syntax;
	struct re_insn *insns;
	size_t ninsns;
	size_t capinsns;
	struct re_set *sets;
	size_t nsets;
	size_t capsets;
	size_t re_nsub;
	size_t nloops;
	uint8_t has_backrefs;
	uint8_t has_bounded_loops;
	uint8_t can_be_null;
};

static unsigned char translate_byte(const unsigned char *tr, unsigned char c, reg_syntax_t syntax)
{
	if (tr)
		c = tr[c];
	if (syntax & RE_ICASE)
		c = (unsigned char)tolower(c);
	return c;
}

static int is_word_byte(unsigned char c)
{
	return isalnum(c) || c == '_';
}

static void set_bit(struct re_set *s, unsigned char c)
{
	s->bits[c >> 3] |= (uint8_t)(1U << (c & 7));
}

static int test_bit(const struct re_set *s, unsigned char c)
{
	return (s->bits[c >> 3] >> (c & 7)) & 1;
}

struct compiler {
	const unsigned char *pat;
	const unsigned char *end;
	reg_syntax_t syntax;
	const unsigned char *translate;
	struct re_gnu_prog *prog;
	uint32_t closed_mask;
	int depth;
	const char *err;
};

static int ensure_insns(struct compiler *c, size_t need)
{
	struct re_gnu_prog *p = c->prog;
	size_t ncap;
	struct re_insn *ni;

	if (need > RE_GNU_MAX_INSNS) {
		c->err = "Regular expression too big";
		return -1;
	}
	if (need <= p->capinsns)
		return 0;
	ncap = p->capinsns ? p->capinsns : 64;
	while (ncap < need) {
		if (ncap > RE_GNU_MAX_INSNS / 2) {
			ncap = RE_GNU_MAX_INSNS;
			break;
		}
		ncap *= 2;
	}
	if (ncap > SIZE_MAX / sizeof(*ni)) {
		c->err = "Memory exhausted";
		return -1;
	}
	ni = realloc(p->insns, ncap * sizeof(*ni));
	if (!ni) {
		c->err = "Memory exhausted";
		return -1;
	}
	p->insns = ni;
	p->capinsns = ncap;
	return 0;
}

static int emit(struct compiler *c, unsigned char op, unsigned char ch,
		int32_t target, uint32_t id, int32_t a, int32_t b)
{
	struct re_gnu_prog *p = c->prog;
	if (p->ninsns >= RE_GNU_MAX_INSNS || ensure_insns(c, p->ninsns + 1) < 0)
		return -1;
	p->insns[p->ninsns].op = op;
	p->insns[p->ninsns].ch = ch;
	p->insns[p->ninsns].target = target;
	p->insns[p->ninsns].id = id;
	p->insns[p->ninsns].a = a;
	p->insns[p->ninsns].b = b;
	return (int)p->ninsns++;
}

static int alloc_set(struct compiler *c)
{
	struct re_gnu_prog *p = c->prog;
	if (p->nsets >= RE_GNU_MAX_SETS) {
		c->err = "Regular expression too big";
		return -1;
	}
	if (p->nsets == p->capsets) {
		size_t ncap = p->capsets ? p->capsets : 8;
		struct re_set *ns;
		if (ncap > RE_GNU_MAX_SETS / 2)
			ncap = RE_GNU_MAX_SETS;
		else if (p->capsets)
			ncap *= 2;
		if (ncap > SIZE_MAX / sizeof(*ns)) {
			c->err = "Memory exhausted";
			return -1;
		}
		ns = realloc(p->sets, ncap * sizeof(*ns));
		if (!ns) {
			c->err = "Memory exhausted";
			return -1;
		}
		p->sets = ns;
		p->capsets = ncap;
	}
	memset(&p->sets[p->nsets], 0, sizeof(struct re_set));
	return (int)p->nsets++;
}

/* Returns 1 if p is at a branch separator (|, \|, \n-alt) and advances *alt_len */
static int check_alt_sep(const struct compiler *c, const unsigned char *p, size_t *sep_len)
{
	if (p >= c->end)
		return 0;
	if (*p == '\n' && (c->syntax & RE_NEWLINE_ALT)) {
		*sep_len = 1;
		return 1;
	}
	if (!(c->syntax & RE_LIMITED_OPS)) {
		if (*p == '|' && (c->syntax & RE_NO_BK_VBAR)) {
			*sep_len = 1;
			return 1;
		}
		if (*p == '\\' && p + 1 < c->end && p[1] == '|' && !(c->syntax & RE_NO_BK_VBAR)) {
			*sep_len = 2;
			return 1;
		}
	}
	return 0;
}

static int is_branch_delim(const struct compiler *c, const unsigned char *p)
{
	size_t slen = 0;
	if (p >= c->end)
		return 1;
	if (check_alt_sep(c, p, &slen))
		return 1;
	if (*p == ')' && (c->syntax & RE_NO_BK_PARENS)) {
		if (c->depth > 0 || !(c->syntax & RE_UNMATCHED_RIGHT_PAREN_ORD))
			return 1;
	}
	if (*p == '\\' && p + 1 < c->end && p[1] == ')' && !(c->syntax & RE_NO_BK_PARENS))
		return 1;
	return 0;
}

static int match_cclass(const unsigned char *name, size_t nlen, struct re_set *s)
{
	int (*fn)(int) = NULL;
	int i;
	if (nlen == 5 && memcmp(name, "alnum", 5) == 0) fn = isalnum;
	else if (nlen == 5 && memcmp(name, "alpha", 5) == 0) fn = isalpha;
	else if (nlen == 5 && memcmp(name, "blank", 5) == 0) fn = isblank;
	else if (nlen == 5 && memcmp(name, "cntrl", 5) == 0) fn = iscntrl;
	else if (nlen == 5 && memcmp(name, "digit", 5) == 0) fn = isdigit;
	else if (nlen == 5 && memcmp(name, "graph", 5) == 0) fn = isgraph;
	else if (nlen == 5 && memcmp(name, "lower", 5) == 0) fn = islower;
	else if (nlen == 5 && memcmp(name, "print", 5) == 0) fn = isprint;
	else if (nlen == 5 && memcmp(name, "punct", 5) == 0) fn = ispunct;
	else if (nlen == 5 && memcmp(name, "space", 5) == 0) fn = isspace;
	else if (nlen == 5 && memcmp(name, "upper", 5) == 0) fn = isupper;
	else if (nlen == 6 && memcmp(name, "xdigit", 6) == 0) fn = isxdigit;
	else
		return -1;
	for (i = 0; i < 256; i++) {
		if (fn(i))
			set_bit(s, (unsigned char)i);
	}
	return 0;
}

static void finalize_set(struct re_set *s, const unsigned char *tr, reg_syntax_t syntax, int neg)
{
	struct re_set out;
	int i;

	if (tr || (syntax & RE_ICASE)) {
		memset(&out, 0, sizeof(out));
		for (i = 0; i < 256; i++) {
			if (test_bit(s, (unsigned char)i))
				set_bit(&out, translate_byte(tr, (unsigned char)i, syntax));
		}
		*s = out;
	}
	if (neg) {
		for (i = 0; i < 32; i++)
			s->bits[i] = (uint8_t)~s->bits[i];
		if (syntax & RE_HAT_LISTS_NOT_NEWLINE) {
			unsigned char nl = translate_byte(tr, '\n', syntax);
			s->bits[nl >> 3] &= (uint8_t)~(1U << (nl & 7));
		}
	}
}

static int parse_bracket(struct compiler *c, const unsigned char **pp)
{
	const unsigned char *p = *pp + 1;
	int neg = 0, first = 1;
	int set_idx = alloc_set(c);
	struct re_set raw;
	int has_prev = 0;
	unsigned char prev_ch = 0;

	if (set_idx < 0)
		return -1;
	memset(&raw, 0, sizeof(raw));

	if (p < c->end && *p == '^') {
		neg = 1;
		p++;
	}
	while (p < c->end) {
		unsigned char ch;

		if (*p == ']' && !first) {
			struct re_set *dst = &c->prog->sets[set_idx];
			p++;
			*dst = raw;
			finalize_set(dst, c->translate, c->syntax, neg);
			*pp = p;
			return emit(c, OP_SET, 0, 0, (uint32_t)set_idx, 0, 0);
		}
		first = 0;

		if (*p == '\\' && (c->syntax & RE_BACKSLASH_ESCAPE_IN_LISTS)) {
			p++;
			if (p >= c->end) {
				c->err = "Unmatched [ or [^";
				return -1;
			}
			ch = *p++;
			set_bit(&raw, ch);
			has_prev = 1;
			prev_ch = ch;
			continue;
		}

		if (*p == '[' && p + 1 < c->end &&
		    ((p[1] == ':' && (c->syntax & RE_CHAR_CLASSES)) || p[1] == '.' || p[1] == '=')) {
			unsigned char kind = p[1];
			const unsigned char *q = p + 2;
			while (q + 1 < c->end && !(q[0] == kind && q[1] == ']'))
				q++;
			if (q + 1 >= c->end) {
				c->err = "Unmatched [ or [^";
				return -1;
			}
			if (kind == ':') {
				if (match_cclass(p + 2, (size_t)(q - (p + 2)), &raw) < 0) {
					c->err = "Invalid character class name";
					return -1;
				}
				p = q + 2;
				has_prev = 0;
				continue;
			}
			if (q - (p + 2) != 1) {
				c->err = "Invalid collation character";
				return -1;
			}
			ch = p[2];
			p = q + 2;
			set_bit(&raw, ch);
			has_prev = 1;
			prev_ch = ch;
			continue;
		}

		if (*p == '-' && has_prev && p + 1 < c->end && p[1] != ']') {
			unsigned char end_ch;
			int k;
			p++;
			if (*p == '\\' && (c->syntax & RE_BACKSLASH_ESCAPE_IN_LISTS)) {
				p++;
				if (p >= c->end) {
					c->err = "Unmatched [ or [^";
					return -1;
				}
				end_ch = *p++;
			} else if (*p == '[' && p + 1 < c->end && (p[1] == '.' || p[1] == '=')) {
				unsigned char kind = p[1];
				const unsigned char *q = p + 2;
				while (q + 1 < c->end && !(q[0] == kind && q[1] == ']'))
					q++;
				if (q + 1 >= c->end) {
					c->err = "Unmatched [ or [^";
					return -1;
				}
				if (q - (p + 2) != 1) {
					c->err = "Invalid collation character";
					return -1;
				}
				end_ch = p[2];
				p = q + 2;
			} else {
				end_ch = *p++;
			}
			if (prev_ch > end_ch) {
				if (c->syntax & RE_NO_EMPTY_RANGES) {
					c->err = "Invalid range end";
					return -1;
				}
			} else {
				for (k = prev_ch; k <= end_ch; k++)
					set_bit(&raw, (unsigned char)k);
			}
			has_prev = 0;
			continue;
		}

		ch = *p++;
		set_bit(&raw, ch);
		has_prev = 1;
		prev_ch = ch;
	}
	c->err = "Unmatched [ or [^";
	return -1;
}

static int parse_interval(struct compiler *c, const unsigned char **pp,
			  int *min_out, int *max_out)
{
	const unsigned char *p = *pp;
	int bk = !(c->syntax & RE_NO_BK_BRACES);
	unsigned long m = 0, n = 0;
	int has_comma = 0, has_n = 0;

	if (!(c->syntax & RE_INTERVALS))
		return 0;
	if (bk) {
		if (p + 1 >= c->end || p[0] != '\\' || p[1] != '{')
			return 0;
		p += 2;
	} else {
		if (p >= c->end || *p != '{')
			return 0;
		p++;
	}

	if (p >= c->end || !isdigit(*p))
		goto invalid;
	while (p < c->end && isdigit(*p)) {
		m = m * 10 + (unsigned long)(*p - '0');
		if (m > RE_DUP_MAX)
			goto invalid;
		p++;
	}
	if (p < c->end && *p == ',') {
		has_comma = 1;
		p++;
		if (p < c->end && isdigit(*p)) {
			has_n = 1;
			while (p < c->end && isdigit(*p)) {
				n = n * 10 + (unsigned long)(*p - '0');
				if (n > RE_DUP_MAX)
					goto invalid;
				p++;
			}
		}
	}
	if (bk) {
		if (p + 1 >= c->end || p[0] != '\\' || p[1] != '}')
			goto invalid;
		p += 2;
	} else {
		if (p >= c->end || *p != '}')
			goto invalid;
		p++;
	}
	if (has_comma && has_n && m > n)
		goto invalid;
	*min_out = (int)m;
	*max_out = has_comma ? (has_n ? (int)n : -1) : (int)m;
	*pp = p;
	return 1;

invalid:
	if (c->syntax & RE_INVALID_INTERVAL_ORD)
		return 0;
	c->err = "Invalid content of \\{\\}";
	return -1;
}

static int parse_alt(struct compiler *c, const unsigned char **pp);

static int is_quantifier_peek(const struct compiler *c, const unsigned char *p)
{
	if (p >= c->end)
		return 0;
	if (*p == '*')
		return 1;
	if (!(c->syntax & RE_LIMITED_OPS)) {
		if (c->syntax & RE_BK_PLUS_QM) {
			if (*p == '\\' && p + 1 < c->end && (p[1] == '+' || p[1] == '?'))
				return 1;
		} else if (*p == '+' || *p == '?') {
			return 1;
		}
	}
	if (c->syntax & RE_INTERVALS) {
		if ((c->syntax & RE_NO_BK_BRACES) && *p == '{')
			return 1;
		if (!(c->syntax & RE_NO_BK_BRACES) && *p == '\\' && p + 1 < c->end && p[1] == '{')
			return 1;
	}
	return 0;
}

static int wrap_loop(struct compiler *c, size_t start_pc, int qmin, int qmax)
{
	struct re_gnu_prog *p = c->prog;
	size_t body_len = p->ninsns - start_pc;
	size_t loop_id;

	if (qmin == 1 && qmax == 1)
		return 0;
	if (p->nloops >= RE_GNU_MAX_LOOPS || p->ninsns > RE_GNU_MAX_INSNS - 3) {
		c->err = "Regular expression too big";
		return -1;
	}
	if (qmin != 0 || qmax != -1)
		p->has_bounded_loops = 1;
	if (ensure_insns(c, p->ninsns + 3) < 0)
		return -1;
	loop_id = p->nloops++;
	memmove(&p->insns[start_pc + 2], &p->insns[start_pc],
		body_len * sizeof(struct re_insn));
	p->ninsns += 2;

	p->insns[start_pc].op = OP_LOOP_PREP;
	p->insns[start_pc].ch = 0;
	p->insns[start_pc].target = 0;
	p->insns[start_pc].id = (uint32_t)loop_id;
	p->insns[start_pc].a = 0;
	p->insns[start_pc].b = 0;

	p->insns[start_pc + 1].op = OP_LOOP_STEP;
	p->insns[start_pc + 1].ch = 0;
	p->insns[start_pc + 1].target = (int32_t)(body_len + 2);
	p->insns[start_pc + 1].id = (uint32_t)loop_id;
	p->insns[start_pc + 1].a = qmin;
	p->insns[start_pc + 1].b = qmax;

	return emit(c, OP_LOOP_END, 0, -(int32_t)(body_len + 1),
		    (uint32_t)loop_id, qmin, qmax) < 0 ? -1 : 0;
}

static int parse_seq(struct compiler *c, const unsigned char **pp)
{
	const unsigned char *p = *pp;
	int at_branch_start = 1;
	int have_prev = 0;
	int prev_is_quant = 0;
	size_t prev_start = c->prog->ninsns;

	while (!is_branch_delim(c, p)) {
		size_t atom_start = c->prog->ninsns;
		int did_atom = 0;
		int did_anchor = 0;

		if (!have_prev && is_quantifier_peek(c, p)) {
			if (!(c->syntax & RE_CONTEXT_INDEP_OPS)) {
				if (*p == '\\') {
					p++;
					if (p >= c->end) {
						c->err = "Trailing backslash";
						return -1;
					}
				}
				if (emit(c, OP_CHAR, translate_byte(c->translate, *p++, c->syntax),
					 0, 0, 0, 0) < 0)
					return -1;
				have_prev = 1;
				prev_is_quant = 0;
				prev_start = atom_start;
				at_branch_start = 0;
				continue;
			}
			if (c->syntax & RE_CONTEXT_INVALID_OPS) {
				c->err = "Invalid preceding regular expression";
				return -1;
			}
		}

		if ((*p == '(' && (c->syntax & RE_NO_BK_PARENS)) ||
		    (*p == '\\' && p + 1 < c->end && p[1] == '(' && !(c->syntax & RE_NO_BK_PARENS))) {
			int bk = (*p == '\\');
			size_t grp_id;

			if (c->depth >= RE_MAX_NEST || c->prog->re_nsub >= RE_GNU_MAX_NSUB) {
				c->err = "Regular expression too big";
				return -1;
			}
			p += bk ? 2 : 1;
			grp_id = ++c->prog->re_nsub;
			if (emit(c, OP_SAVE_START, 0, 0, (uint32_t)grp_id, 0, 0) < 0)
				return -1;
			c->depth++;
			if (parse_alt(c, &p) < 0) {
				c->depth--;
				return -1;
			}
			c->depth--;
			if (bk) {
				if (p + 1 >= c->end || p[0] != '\\' || p[1] != ')') {
					c->err = "Unmatched ( or \\(";
					return -1;
				}
				p += 2;
			} else {
				if (p >= c->end || *p != ')') {
					c->err = "Unmatched ( or \\(";
					return -1;
				}
				p++;
			}
			if (emit(c, OP_SAVE_END, 0, 0, (uint32_t)grp_id, 0, 0) < 0)
				return -1;
			if (grp_id >= 1 && grp_id <= 9)
				c->closed_mask |= (1U << grp_id);
			did_atom = 1;
		} else if ((*p == ')' && (c->syntax & RE_NO_BK_PARENS)) ||
			   (*p == '\\' && p + 1 < c->end && p[1] == ')' && !(c->syntax & RE_NO_BK_PARENS))) {
			unsigned char ch = (*p == '\\') ? p[1] : *p;
			p += (*p == '\\') ? 2 : 1;
			if (emit(c, OP_CHAR, translate_byte(c->translate, ch, c->syntax),
				 0, 0, 0, 0) < 0)
				return -1;
			did_atom = 1;
		} else if (*p == '[') {
			if (parse_bracket(c, &p) < 0)
				return -1;
			did_atom = 1;
		} else if (*p == '.') {
			p++;
			if (emit(c, OP_ANY, 0, 0, 0, 0, 0) < 0)
				return -1;
			did_atom = 1;
		} else if (*p == '^' &&
			   ((c->syntax & (RE_CONTEXT_INDEP_ANCHORS | RE_CARET_ANCHORS_HERE)) ||
			    at_branch_start)) {
			p++;
			if (emit(c, OP_BOL, 0, 0, 0, 0, 0) < 0)
				return -1;
			did_anchor = 1;
		} else if (*p == '$' &&
			   ((c->syntax & RE_CONTEXT_INDEP_ANCHORS) || is_branch_delim(c, p + 1))) {
			p++;
			if (emit(c, OP_EOL, 0, 0, 0, 0, 0) < 0)
				return -1;
			did_anchor = 1;
		} else if (*p == '\\') {
			unsigned char nc;
			int handled = 0;

			if (p + 1 >= c->end) {
				c->err = "Trailing backslash";
				return -1;
			}
			nc = p[1];
			if (!(c->syntax & RE_LIMITED_OPS) && (c->syntax & RE_BK_PLUS_QM) &&
			    (nc == '+' || nc == '?'))
				goto check_quant;
			if ((c->syntax & RE_INTERVALS) && !(c->syntax & RE_NO_BK_BRACES) && nc == '{')
				goto check_quant;

			if (!(c->syntax & RE_NO_BK_REFS) && nc >= '1' && nc <= '9') {
				uint32_t ref = (uint32_t)(nc - '0');
				if (!(c->closed_mask & (1U << ref))) {
					c->err = "Invalid back reference";
					return -1;
				}
				p += 2;
				c->prog->has_backrefs = 1;
				if (emit(c, OP_BACKREF, 0, 0, ref, 0, 0) < 0)
					return -1;
				did_atom = 1;
				handled = 1;
			} else if (!(c->syntax & RE_NO_GNU_OPS)) {
				int op = -1;
				int anchor = 0;
				switch (nc) {
				case '<': op = OP_WORDBEG; anchor = 1; break;
				case '>': op = OP_WORDEND; anchor = 1; break;
				case 'b': op = OP_WORDBOUND; anchor = 1; break;
				case 'B': op = OP_NOTWORDBOUND; anchor = 1; break;
				case '`': op = OP_BEGBUF; anchor = 1; break;
				case '\'': op = OP_ENDBUF; anchor = 1; break;
				case 'w': op = OP_WORDCHAR; break;
				case 'W': op = OP_NOTWORDCHAR; break;
				case 's': op = OP_SPACE; break;
				case 'S': op = OP_NOTSPACE; break;
				default: break;
				}
				if (op >= 0) {
					p += 2;
					if (emit(c, (unsigned char)op, 0, 0, 0, 0, 0) < 0)
						return -1;
					if (anchor)
						did_anchor = 1;
					else
						did_atom = 1;
					handled = 1;
				}
			}
			if (!handled) {
				p += 2;
				if (emit(c, OP_CHAR, translate_byte(c->translate, nc, c->syntax),
					 0, 0, 0, 0) < 0)
					return -1;
				did_atom = 1;
			}
		} else if (*p == '*' ||
			   (!(c->syntax & RE_LIMITED_OPS) && !(c->syntax & RE_BK_PLUS_QM) &&
			    (*p == '+' || *p == '?')) ||
			   ((c->syntax & RE_INTERVALS) && (c->syntax & RE_NO_BK_BRACES) && *p == '{')) {
			goto check_quant;
		} else {
			if (emit(c, OP_CHAR, translate_byte(c->translate, *p++, c->syntax),
				 0, 0, 0, 0) < 0)
				return -1;
			did_atom = 1;
		}

		if (did_anchor) {
			have_prev = 0;
			prev_is_quant = 0;
			prev_start = atom_start;
			at_branch_start = 0;
			continue;
		}

check_quant:
		if (did_atom) {
			have_prev = 1;
			prev_is_quant = 0;
			prev_start = atom_start;
			at_branch_start = 0;
		}

		for (;;) {
			const unsigned char *tok_p = p;
			int qmin = 0, qmax = -1;
			int is_q = 0;

			if (p >= c->end)
				break;
			if (*p == '*') {
				qmin = 0;
				qmax = -1;
				p++;
				is_q = 1;
			} else if (!(c->syntax & RE_LIMITED_OPS) &&
				   ((c->syntax & RE_BK_PLUS_QM) ?
				    (*p == '\\' && p + 1 < c->end && (p[1] == '+' || p[1] == '?')) :
				    (*p == '+' || *p == '?'))) {
				unsigned char qch = (*p == '\\') ? p[1] : *p;
				p += (*p == '\\') ? 2 : 1;
				qmin = (qch == '+') ? 1 : 0;
				qmax = (qch == '+') ? -1 : 1;
				is_q = 1;
			} else {
				int iv = parse_interval(c, &p, &qmin, &qmax);
				if (iv < 0)
					return -1;
				if (iv > 0) {
					is_q = 1;
				} else if ((*p == '{' && (c->syntax & RE_INTERVALS) &&
					    (c->syntax & RE_NO_BK_BRACES)) ||
					   (*p == '\\' && p + 1 < c->end && p[1] == '{' &&
					    (c->syntax & RE_INTERVALS) &&
					    !(c->syntax & RE_NO_BK_BRACES))) {
					unsigned char ch = '{';
					p += (*p == '\\') ? 2 : 1;
					atom_start = c->prog->ninsns;
					if (emit(c, OP_CHAR, translate_byte(c->translate, ch, c->syntax),
						 0, 0, 0, 0) < 0)
						return -1;
					have_prev = 1;
					prev_is_quant = 0;
					prev_start = atom_start;
					at_branch_start = 0;
					continue;
				}
			}

			if (!is_q)
				break;
			if (!have_prev) {
				/* RE_CONTEXT_INDEP_OPS with !RE_CONTEXT_INVALID_OPS and no atom: treat starter byte as literal */
				unsigned char lit = (*tok_p == '\\' && tok_p + 1 < c->end) ? tok_p[1] : *tok_p;
				p = tok_p + ((*tok_p == '\\') ? 2 : 1);
				atom_start = c->prog->ninsns;
				if (emit(c, OP_CHAR, translate_byte(c->translate, lit, c->syntax),
					 0, 0, 0, 0) < 0)
					return -1;
				have_prev = 1;
				prev_is_quant = 0;
				prev_start = atom_start;
				at_branch_start = 0;
				break;
			}
			if (prev_is_quant) {
				if (c->syntax & (RE_CONTEXT_INVALID_DUP | RE_CONTEXT_INVALID_OPS)) {
					c->err = "Invalid preceding regular expression";
					return -1;
				}
			}
			prev_is_quant = 1;
			if (wrap_loop(c, prev_start, qmin, qmax) < 0)
				return -1;
		}
	}

	*pp = p;
	return 0;
}

static int parse_alt(struct compiler *c, const unsigned char **pp)
{
	const unsigned char *p = *pp;
	size_t alt_start = c->prog->ninsns;
	size_t sep_len = 0;
	size_t *jmp_pcs = NULL;
	size_t njmps = 0, capjmps = 0;
	int split_pc = -1;
	int rc = 0;

	for (;;) {
		size_t branch_start;
		int more;

		if (split_pc >= 0) {
			c->prog->insns[split_pc].target =
				(int32_t)(c->prog->ninsns - (size_t)split_pc);
		}

		branch_start = c->prog->ninsns;
		if (parse_seq(c, &p) < 0) {
			rc = -1;
			goto out;
		}

		more = check_alt_sep(c, p, &sep_len);
		if (!more && njmps == 0)
			break;

		if (more) {
			/* Wrap current branch with OP_SPLIT ahead of branch_start and OP_JUMP after */
			size_t branch_len = c->prog->ninsns - branch_start;
			if (c->prog->ninsns > RE_GNU_MAX_INSNS - 2 ||
			    ensure_insns(c, c->prog->ninsns + 2) < 0) {
				if (!c->err)
					c->err = "Regular expression too big";
				rc = -1;
				goto out;
			}
			memmove(&c->prog->insns[branch_start + 1],
				&c->prog->insns[branch_start],
				branch_len * sizeof(struct re_insn));
			c->prog->ninsns++;
			c->prog->insns[branch_start].op = OP_SPLIT;
			c->prog->insns[branch_start].ch = 0;
			c->prog->insns[branch_start].target = 0; /* patched on next branch */
			c->prog->insns[branch_start].id = 0;
			c->prog->insns[branch_start].a = 0;
			c->prog->insns[branch_start].b = 0;
			split_pc = (int)branch_start;

			if (njmps == capjmps) {
				size_t ncap = capjmps ? capjmps : 4;
				size_t *nj;
				if (ncap > RE_GNU_MAX_INSNS / 2) {
					c->err = "Regular expression too big";
					rc = -1;
					goto out;
				}
				if (capjmps)
					ncap *= 2;
				if (ncap > SIZE_MAX / sizeof(*nj)) {
					c->err = "Memory exhausted";
					rc = -1;
					goto out;
				}
				nj = realloc(jmp_pcs, ncap * sizeof(*nj));
				if (!nj) {
					c->err = "Memory exhausted";
					rc = -1;
					goto out;
				}
				jmp_pcs = nj;
				capjmps = ncap;
			}
			jmp_pcs[njmps++] = c->prog->ninsns;
			if (emit(c, OP_JUMP, 0, 0, 0, 0, 0) < 0) {
				rc = -1;
				goto out;
			}
			p += sep_len;
			continue;
		}
		break;
	}

	if (njmps > 0) {
		size_t end_pc = c->prog->ninsns;
		size_t i;
		for (i = 0; i < njmps; i++)
			c->prog->insns[jmp_pcs[i]].target = (int32_t)(end_pc - jmp_pcs[i]);
	}
	(void)alt_start;
	*pp = p;

out:
	free(jmp_pcs);
	return rc;
}

struct walk_stk {
	size_t *stk;
	uint8_t *vis;
	size_t n;
	size_t cap;
	size_t top;
};

static void walk_push(struct walk_stk *ws, size_t target)
{
	if (target < ws->n && !ws->vis[target] && ws->top < ws->cap) {
		ws->vis[target] = 1;
		ws->stk[ws->top++] = target;
	}
}

static void walk_push_rel(struct walk_stk *ws, size_t pc, int32_t rel)
{
	ssize_t target = (ssize_t)pc + (ssize_t)rel;
	if (target >= 0)
		walk_push(ws, (size_t)target);
}

static void walk_nullable_and_fastmap(const struct re_gnu_prog *prog, const unsigned char *tr,
				      char *fastmap, int *nullable_out)
{
	size_t n = prog->ninsns;
	size_t cap = n ? n : 1;
	struct walk_stk ws;
	int can_null = 0;
	int i;

	ws.vis = calloc(cap, 1);
	ws.stk = malloc(cap * sizeof(size_t));
	ws.n = n;
	ws.cap = cap;
	ws.top = 0;

	if (fastmap)
		memset(fastmap, 0, 256);
	if (!ws.vis || !ws.stk) {
		if (fastmap)
			memset(fastmap, 1, 256);
		if (nullable_out)
			*nullable_out = 1;
		free(ws.vis);
		free(ws.stk);
		return;
	}

	walk_push(&ws, 0);
	while (ws.top > 0) {
		size_t pc = ws.stk[--ws.top];
		const struct re_insn *in = &prog->insns[pc];

		switch (in->op) {
		case OP_END:
			can_null = 1;
			break;
		case OP_CHAR:
			if (fastmap) {
				for (i = 0; i < 256; i++) {
					if (translate_byte(tr, (unsigned char)i, prog->syntax) == in->ch)
						fastmap[i] = 1;
				}
			}
			break;
		case OP_ANY:
			if (fastmap) {
				for (i = 0; i < 256; i++) {
					if (i == '\n' && !(prog->syntax & RE_DOT_NEWLINE))
						continue;
					if (i == '\0' && (prog->syntax & RE_DOT_NOT_NULL))
						continue;
					fastmap[i] = 1;
				}
			}
			break;
		case OP_SET:
			if (fastmap) {
				const struct re_set *s = &prog->sets[in->id];
				for (i = 0; i < 256; i++) {
					unsigned char tc = translate_byte(tr, (unsigned char)i, prog->syntax);
					if (test_bit(s, tc))
						fastmap[i] = 1;
				}
			}
			break;
		case OP_WORDCHAR:
			if (fastmap) {
				for (i = 0; i < 256; i++)
					if (is_word_byte((unsigned char)i))
						fastmap[i] = 1;
			}
			break;
		case OP_NOTWORDCHAR:
			if (fastmap) {
				for (i = 0; i < 256; i++)
					if (!is_word_byte((unsigned char)i))
						fastmap[i] = 1;
			}
			break;
		case OP_SPACE:
			if (fastmap) {
				for (i = 0; i < 256; i++)
					if (isspace(i))
						fastmap[i] = 1;
			}
			break;
		case OP_NOTSPACE:
			if (fastmap) {
				for (i = 0; i < 256; i++)
					if (!isspace(i))
						fastmap[i] = 1;
			}
			break;
		case OP_BACKREF:
			if (fastmap)
				memset(fastmap, 1, 256);
			can_null = 1;
			break;
		case OP_EOL:
			if (fastmap)
				fastmap['\n'] = 1;
			walk_push(&ws, pc + 1);
			break;
		case OP_ENDBUF:
		case OP_WORDEND:
		case OP_WORDBOUND:
		case OP_NOTWORDBOUND:
			if (fastmap)
				memset(fastmap, 1, 256);
			walk_push(&ws, pc + 1);
			break;
		case OP_BOL:
		case OP_BEGBUF:
		case OP_WORDBEG:
		case OP_SAVE_START:
		case OP_SAVE_END:
		case OP_LOOP_PREP:
			walk_push(&ws, pc + 1);
			break;
		case OP_JUMP:
			walk_push_rel(&ws, pc, in->target);
			break;
		case OP_SPLIT:
			walk_push(&ws, pc + 1);
			walk_push_rel(&ws, pc, in->target);
			break;
		case OP_LOOP_STEP:
			if (in->a == 0)
				walk_push_rel(&ws, pc, in->target);
			if (in->b != 0)
				walk_push(&ws, pc + 1);
			break;
		case OP_LOOP_END:
			walk_push(&ws, pc + 1);
			walk_push_rel(&ws, pc, in->target);
			break;
		}
	}

	if (fastmap && can_null)
		memset(fastmap, 1, 256);
	if (nullable_out)
		*nullable_out = can_null;
	free(ws.vis);
	free(ws.stk);
}

hidden void __re_gnu_free(void *vp)
{
	struct re_gnu_prog *prog = vp;
	if (!prog || prog->magic != (uintptr_t)RE_GNU_USED_TAG)
		return;
	free(prog->insns);
	free(prog->sets);
	prog->magic = 0;
	free(prog);
}

const char *re_compile_pattern(const char *pattern, size_t length,
			       struct re_pattern_buffer *bufp)
{
	struct re_gnu_prog *prog;
	struct compiler c;
	const unsigned char *p;
	int nullable = 0;

	if (!bufp || (!pattern && length > 0))
		return "Invalid regular expression";
	if (length >= RE_GNU_INPUT_LIMIT)
		return "Regular expression too big";

	if (bufp->buffer && bufp->used == RE_GNU_USED_TAG &&
	    bufp->allocated == sizeof(struct re_gnu_prog)) {
		__re_gnu_free(bufp->buffer);
		bufp->buffer = NULL;
		bufp->allocated = 0;
		bufp->used = 0;
	}

	prog = calloc(1, sizeof(*prog));
	if (!prog)
		return "Memory exhausted";
	prog->magic = (uintptr_t)RE_GNU_USED_TAG;
	prog->syntax = re_syntax_options;

	memset(&c, 0, sizeof(c));
	c.pat = (const unsigned char *)pattern;
	c.end = c.pat + length;
	c.syntax = re_syntax_options;
	c.translate = bufp->translate;
	c.prog = prog;

	p = c.pat;
	if (parse_alt(&c, &p) < 0)
		goto fail;
	if (p < c.end) {
		c.err = "Unmatched ) or \\)";
		goto fail;
	}
	if (emit(&c, OP_END, 0, 0, 0, 0, 0) < 0)
		goto fail;

	walk_nullable_and_fastmap(prog, bufp->translate, NULL, &nullable);
	prog->can_be_null = (uint8_t)nullable;

	bufp->buffer = (struct re_dfa_t *)prog;
	bufp->allocated = sizeof(*prog);
	bufp->used = RE_GNU_USED_TAG;
	bufp->syntax = c.syntax;
	bufp->re_nsub = prog->re_nsub;
	bufp->can_be_null = prog->can_be_null;
	bufp->regs_allocated = REGS_UNALLOCATED;
	bufp->fastmap_accurate = 0;
	bufp->no_sub = (c.syntax & RE_NO_SUB) ? 1 : 0;
	bufp->not_bol = 0;
	bufp->not_eol = 0;
	bufp->newline_anchor = 1;
	return NULL;

fail:
	__re_gnu_free(prog);
	bufp->buffer = NULL;
	bufp->allocated = 0;
	bufp->used = 0;
	return c.err ? c.err : "Invalid regular expression";
}

int re_compile_fastmap(struct re_pattern_buffer *bufp)
{
	struct re_gnu_prog *prog;
	if (!bufp || !bufp->fastmap || !bufp->buffer || bufp->used != RE_GNU_USED_TAG)
		return -2;
	prog = (struct re_gnu_prog *)bufp->buffer;
	if (prog->magic != (uintptr_t)RE_GNU_USED_TAG)
		return -2;
	walk_nullable_and_fastmap(prog, bufp->translate, bufp->fastmap, NULL);
	bufp->fastmap_accurate = 1;
	return 0;
}

static unsigned char char_at(const unsigned char *s1, size_t l1,
			     const unsigned char *s2, size_t pos)
{
	return pos < l1 ? s1[pos] : s2[pos - l1];
}

enum undo_kind {
	UNDO_REG_START = 0,
	UNDO_REG_END,
	UNDO_LOOP_CNT,
	UNDO_LOOP_ENTER
};

struct undo_rec {
	unsigned char kind;
	uint32_t idx;
	regoff_t prev;
};

struct bt_frame {
	size_t pc;
	size_t pos;
	size_t undo_mark;
};

static int better_regs(size_t nregs, const regoff_t *s_new, const regoff_t *e_new,
		       const regoff_t *s_best, const regoff_t *e_best)
{
	size_t i;
	for (i = 1; i < nregs; i++) {
		regoff_t len_new = (s_new[i] >= 0 && e_new[i] >= s_new[i]) ? (e_new[i] - s_new[i]) : -1;
		regoff_t len_best = (s_best[i] >= 0 && e_best[i] >= s_best[i]) ? (e_best[i] - s_best[i]) : -1;
		if (len_new != len_best)
			return len_new > len_best;
	}
	return 0;
}

/* Returns matched end offset >= start, -1 on no match, -2 on OOM. */
static regoff_t vm_match_at(const struct re_pattern_buffer *bufp,
			    const struct re_gnu_prog *prog,
			    const unsigned char *s1, size_t l1,
			    const unsigned char *s2, size_t l2,
			    size_t start, size_t stop, int eff_not_bol, int eff_not_eol,
			    regoff_t *out_s, regoff_t *out_e, size_t nregs)
{
	size_t total_len = l1 + l2;
	size_t ninsns = prog->ninsns;
	size_t nloops = prog->nloops;
	size_t bt_cap = 128, bt_len = 0;
	size_t undo_cap = 256, undo_len = 0;
	struct bt_frame *bt = malloc(bt_cap * sizeof(*bt));
	struct undo_rec *undo = malloc(undo_cap * sizeof(*undo));
	regoff_t *cur_s = malloc((nregs ? nregs : 1) * sizeof(regoff_t));
	regoff_t *cur_e = malloc((nregs ? nregs : 1) * sizeof(regoff_t));
	regoff_t *best_s = malloc((nregs ? nregs : 1) * sizeof(regoff_t));
	regoff_t *best_e = malloc((nregs ? nregs : 1) * sizeof(regoff_t));
	regoff_t *loop_cnt = nloops ? calloc(nloops, sizeof(regoff_t)) : NULL;
	regoff_t *loop_enter = nloops ? malloc(nloops * sizeof(regoff_t)) : NULL;
	uint8_t *visits = NULL;
	uint8_t visit_cap = (nregs <= 1) ? 1 : 16;
	regoff_t best_end = -1;
	size_t pc = 0, pos = start;
	size_t i;
	uint32_t steps = 0;
	regoff_t res = -1;

	if (!bt || !undo || !cur_s || !cur_e || !best_s || !best_e ||
	    (nloops && (!loop_cnt || !loop_enter)))
		goto oom;

	for (i = 0; i < nregs; i++) {
		cur_s[i] = cur_e[i] = -1;
		best_s[i] = best_e[i] = -1;
	}
	for (i = 0; i < nloops; i++)
		loop_enter[i] = -1;

	if (!prog->has_backrefs && !prog->has_bounded_loops && stop >= start &&
	    (stop - start + 1) <= 65536 && ninsns <= 4096) {
		size_t span = stop - start + 1;
		if (ninsns <= SIZE_MAX / span) {
			size_t cells = ninsns * span;
			if (cells <= 262144)
				visits = calloc(cells, 1);
		}
	}

	if (nregs > 0)
		cur_s[0] = (regoff_t)start;

	for (;;) {
		int backtrack = 0;

		if (++steps > RE_MAX_STEP)
			break;

		while (pc < ninsns) {
			const struct re_insn *in = &prog->insns[pc];

			if (visits && (in->op == OP_SPLIT || in->op == OP_LOOP_STEP)) {
				size_t m_idx = pc * (stop - start + 1) + (pos - start);
				if (visits[m_idx] >= visit_cap) {
					backtrack = 1;
					break;
				}
				visits[m_idx]++;
			}

			switch (in->op) {
			case OP_END: {
				regoff_t end_off = (regoff_t)pos;
				if (nregs > 0)
					cur_e[0] = end_off;
				if (end_off > best_end ||
				    (end_off == best_end && nregs > 1 &&
				     better_regs(nregs, cur_s, cur_e, best_s, best_e))) {
					best_end = end_off;
					if (nregs > 0) {
						memcpy(best_s, cur_s, nregs * sizeof(regoff_t));
						memcpy(best_e, cur_e, nregs * sizeof(regoff_t));
					}
				}
				backtrack = 1;
				break;
			}
			case OP_CHAR: {
				unsigned char c;
				if (pos >= stop) { backtrack = 1; break; }
				c = translate_byte(bufp->translate, char_at(s1, l1, s2, pos), prog->syntax);
				if (c != in->ch) { backtrack = 1; break; }
				pos++;
				pc++;
				break;
			}
			case OP_ANY: {
				unsigned char c;
				if (pos >= stop) { backtrack = 1; break; }
				c = char_at(s1, l1, s2, pos);
				if (c == '\n' && !(prog->syntax & RE_DOT_NEWLINE)) { backtrack = 1; break; }
				if (c == '\0' && (prog->syntax & RE_DOT_NOT_NULL)) { backtrack = 1; break; }
				pos++;
				pc++;
				break;
			}
			case OP_SET: {
				unsigned char c;
				if (pos >= stop) { backtrack = 1; break; }
				c = translate_byte(bufp->translate, char_at(s1, l1, s2, pos), prog->syntax);
				if (!test_bit(&prog->sets[in->id], c)) { backtrack = 1; break; }
				pos++;
				pc++;
				break;
			}
			case OP_BOL: {
				int ok = (pos == 0 && !eff_not_bol) ||
					 (bufp->newline_anchor && pos > 0 &&
					  char_at(s1, l1, s2, pos - 1) == '\n');
				if (!ok) { backtrack = 1; break; }
				pc++;
				break;
			}
			case OP_EOL: {
				int ok = (pos == total_len && !eff_not_eol) ||
					 (bufp->newline_anchor && pos < total_len &&
					  char_at(s1, l1, s2, pos) == '\n');
				if (!ok) { backtrack = 1; break; }
				pc++;
				break;
			}
			case OP_BEGBUF:
				if (pos != 0) { backtrack = 1; break; }
				pc++;
				break;
			case OP_ENDBUF:
				if (pos != total_len) { backtrack = 1; break; }
				pc++;
				break;
			case OP_WORDBEG: {
				int prev_w = (pos > 0) ? is_word_byte(char_at(s1, l1, s2, pos - 1)) : 0;
				int curr_w = (pos < total_len) ? is_word_byte(char_at(s1, l1, s2, pos)) : 0;
				if (prev_w || !curr_w) { backtrack = 1; break; }
				pc++;
				break;
			}
			case OP_WORDEND: {
				int prev_w = (pos > 0) ? is_word_byte(char_at(s1, l1, s2, pos - 1)) : 0;
				int curr_w = (pos < total_len) ? is_word_byte(char_at(s1, l1, s2, pos)) : 0;
				if (!prev_w || curr_w) { backtrack = 1; break; }
				pc++;
				break;
			}
			case OP_WORDBOUND: {
				int prev_w = (pos > 0) ? is_word_byte(char_at(s1, l1, s2, pos - 1)) : 0;
				int curr_w = (pos < total_len) ? is_word_byte(char_at(s1, l1, s2, pos)) : 0;
				if (prev_w == curr_w) { backtrack = 1; break; }
				pc++;
				break;
			}
			case OP_NOTWORDBOUND: {
				int prev_w = (pos > 0) ? is_word_byte(char_at(s1, l1, s2, pos - 1)) : 0;
				int curr_w = (pos < total_len) ? is_word_byte(char_at(s1, l1, s2, pos)) : 0;
				if (prev_w != curr_w) { backtrack = 1; break; }
				pc++;
				break;
			}
			case OP_WORDCHAR:
				if (pos >= stop || !is_word_byte(char_at(s1, l1, s2, pos))) { backtrack = 1; break; }
				pos++;
				pc++;
				break;
			case OP_NOTWORDCHAR:
				if (pos >= stop || is_word_byte(char_at(s1, l1, s2, pos))) { backtrack = 1; break; }
				pos++;
				pc++;
				break;
			case OP_SPACE:
				if (pos >= stop || !isspace(char_at(s1, l1, s2, pos))) { backtrack = 1; break; }
				pos++;
				pc++;
				break;
			case OP_NOTSPACE:
				if (pos >= stop || isspace(char_at(s1, l1, s2, pos))) { backtrack = 1; break; }
				pos++;
				pc++;
				break;
			case OP_BACKREF: {
				uint32_t g = in->id;
				size_t rs, re, k, j;
				if (g >= nregs || cur_s[g] < 0 || cur_e[g] < cur_s[g]) {
					backtrack = 1;
					break;
				}
				rs = (size_t)cur_s[g];
				re = (size_t)cur_e[g];
				k = re - rs;
				if (pos + k > stop) { backtrack = 1; break; }
				for (j = 0; j < k; j++) {
					unsigned char a = translate_byte(bufp->translate, char_at(s1, l1, s2, rs + j), prog->syntax);
					unsigned char b = translate_byte(bufp->translate, char_at(s1, l1, s2, pos + j), prog->syntax);
					if (a != b)
						break;
				}
				if (j < k) { backtrack = 1; break; }
				pos += k;
				pc++;
				break;
			}
			case OP_SAVE_START: {
				uint32_t g = in->id;
				if (g < nregs) {
					if (undo_len + 2 > undo_cap) {
						size_t ncap = undo_cap * 2;
						struct undo_rec *nu = realloc(undo, ncap * sizeof(*nu));
						if (!nu) goto oom;
						undo = nu;
						undo_cap = ncap;
					}
					undo[undo_len++] = (struct undo_rec){UNDO_REG_START, g, cur_s[g]};
					undo[undo_len++] = (struct undo_rec){UNDO_REG_END, g, cur_e[g]};
					cur_s[g] = (regoff_t)pos;
					cur_e[g] = -1;
				}
				pc++;
				break;
			}
			case OP_SAVE_END: {
				uint32_t g = in->id;
				if (g < nregs) {
					if (undo_len + 1 > undo_cap) {
						size_t ncap = undo_cap * 2;
						struct undo_rec *nu = realloc(undo, ncap * sizeof(*nu));
						if (!nu) goto oom;
						undo = nu;
						undo_cap = ncap;
					}
					undo[undo_len++] = (struct undo_rec){UNDO_REG_END, g, cur_e[g]};
					cur_e[g] = (regoff_t)pos;
				}
				pc++;
				break;
			}
			case OP_JUMP:
				pc = (size_t)((ssize_t)pc + in->target);
				break;
			case OP_SPLIT:
				if (bt_len + 1 > bt_cap) {
					size_t ncap = bt_cap * 2;
					struct bt_frame *nb = realloc(bt, ncap * sizeof(*nb));
					if (!nb) goto oom;
					bt = nb;
					bt_cap = ncap;
				}
				bt[bt_len++] = (struct bt_frame){
					(size_t)((ssize_t)pc + in->target), pos, undo_len
				};
				pc++;
				break;
			case OP_LOOP_PREP: {
				uint32_t lid = in->id;
				if (undo_len + 2 > undo_cap) {
					size_t ncap = undo_cap * 2;
					struct undo_rec *nu = realloc(undo, ncap * sizeof(*nu));
					if (!nu) goto oom;
					undo = nu;
					undo_cap = ncap;
				}
				undo[undo_len++] = (struct undo_rec){UNDO_LOOP_CNT, lid, loop_cnt[lid]};
				undo[undo_len++] = (struct undo_rec){UNDO_LOOP_ENTER, lid, loop_enter[lid]};
				loop_cnt[lid] = 0;
				loop_enter[lid] = -1;
				pc++;
				break;
			}
			case OP_LOOP_STEP: {
				uint32_t lid = in->id;
				int32_t minc = in->a;
				int32_t maxc = in->b;
				size_t after_pc = (size_t)((ssize_t)pc + in->target);

				if (maxc >= 0 && loop_cnt[lid] >= maxc) {
					pc = after_pc;
					break;
				}
				if (loop_cnt[lid] >= minc) {
					if (bt_len + 1 > bt_cap) {
						size_t ncap = bt_cap * 2;
						struct bt_frame *nb = realloc(bt, ncap * sizeof(*nb));
						if (!nb) goto oom;
						bt = nb;
						bt_cap = ncap;
					}
					bt[bt_len++] = (struct bt_frame){after_pc, pos, undo_len};
				}
				if (undo_len + 1 > undo_cap) {
					size_t ncap = undo_cap * 2;
					struct undo_rec *nu = realloc(undo, ncap * sizeof(*nu));
					if (!nu) goto oom;
					undo = nu;
					undo_cap = ncap;
				}
				undo[undo_len++] = (struct undo_rec){UNDO_LOOP_ENTER, lid, loop_enter[lid]};
				loop_enter[lid] = (regoff_t)pos;
				pc++;
				break;
			}
			case OP_LOOP_END: {
				uint32_t lid = in->id;
				int32_t minc = in->a;
				if (undo_len + 1 > undo_cap) {
					size_t ncap = undo_cap * 2;
					struct undo_rec *nu = realloc(undo, ncap * sizeof(*nu));
					if (!nu) goto oom;
					undo = nu;
					undo_cap = ncap;
				}
				undo[undo_len++] = (struct undo_rec){UNDO_LOOP_CNT, lid, loop_cnt[lid]};
				loop_cnt[lid]++;
				if (loop_cnt[lid] > minc && (regoff_t)pos == loop_enter[lid])
					pc++;
				else
					pc = (size_t)((ssize_t)pc + in->target);
				break;
			}
			default:
				backtrack = 1;
				break;
			}

			if (backtrack)
				break;
		}

		if (bt_len == 0)
			break;

		{
			struct bt_frame f = bt[--bt_len];
			while (undo_len > f.undo_mark) {
				struct undo_rec r = undo[--undo_len];
				switch (r.kind) {
				case UNDO_REG_START: cur_s[r.idx] = r.prev; break;
				case UNDO_REG_END: cur_e[r.idx] = r.prev; break;
				case UNDO_LOOP_CNT: loop_cnt[r.idx] = r.prev; break;
				case UNDO_LOOP_ENTER: loop_enter[r.idx] = r.prev; break;
				}
			}
			pc = f.pc;
			pos = f.pos;
		}
	}

	if (best_end >= 0 && out_s && out_e && nregs > 0) {
		memcpy(out_s, best_s, nregs * sizeof(regoff_t));
		memcpy(out_e, best_e, nregs * sizeof(regoff_t));
	}
	res = best_end;
	goto cleanup;

oom:
	res = -2;

cleanup:
	free(bt);
	free(undo);
	free(cur_s);
	free(cur_e);
	free(best_s);
	free(best_e);
	free(loop_cnt);
	free(loop_enter);
	free(visits);
	return res;
}

static int store_regs(struct re_pattern_buffer *bufp, const struct re_gnu_prog *prog,
		      struct re_registers *regs, const regoff_t *s, const regoff_t *e,
		      size_t nmatch_regs)
{
	__re_size_t need = (__re_size_t)(prog->re_nsub + 1);
	__re_size_t alloc_n = need < RE_NREGS ? RE_NREGS : need;
	__re_size_t i;

	if (!regs || bufp->no_sub)
		return 0;

	if (bufp->regs_allocated == REGS_UNALLOCATED) {
		regoff_t *ns = malloc(alloc_n * sizeof(regoff_t));
		regoff_t *ne = malloc(alloc_n * sizeof(regoff_t));
		if (!ns || !ne) {
			free(ns);
			free(ne);
			return -2;
		}
		regs->num_regs = alloc_n;
		regs->start = ns;
		regs->end = ne;
		bufp->regs_allocated = REGS_REALLOCATE;
	} else if (bufp->regs_allocated == REGS_REALLOCATE) {
		if (regs->num_regs < need || !regs->start || !regs->end) {
			regoff_t *ns = realloc(regs->start, alloc_n * sizeof(regoff_t));
			regoff_t *ne;
			if (!ns)
				return -2;
			regs->start = ns;
			ne = realloc(regs->end, alloc_n * sizeof(regoff_t));
			if (!ne)
				return -2;
			regs->end = ne;
			regs->num_regs = alloc_n;
		}
	}

	if (!regs->start || !regs->end)
		return 0;

	for (i = 0; i < regs->num_regs; i++) {
		if (i < nmatch_regs) {
			regs->start[i] = s[i];
			regs->end[i] = e[i];
		} else {
			regs->start[i] = -1;
			regs->end[i] = -1;
		}
	}
	return 0;
}

static regoff_t gnu_search_internal(struct re_pattern_buffer *bufp,
				    const char *string1, regoff_t length1,
				    const char *string2, regoff_t length2,
				    regoff_t start, regoff_t range,
				    struct re_registers *regs, regoff_t stop,
				    int eff_not_bol, int eff_not_eol,
				    regoff_t *match_end_out)
{
	struct re_gnu_prog *prog;
	size_t l1, l2, total_len, ustop;
	size_t nregs;
	regoff_t *tmp_s, *tmp_e;
	regoff_t dir, pos, end_pos;

	if (!bufp || !bufp->buffer || bufp->used != RE_GNU_USED_TAG)
		return -2;
	prog = (struct re_gnu_prog *)bufp->buffer;
	if (prog->magic != (uintptr_t)RE_GNU_USED_TAG)
		return -2;
	if (length1 < 0 || length2 < 0 || stop < 0)
		return -1;

	l1 = (size_t)length1;
	l2 = (size_t)length2;
	if (l1 > (size_t)INT_MAX - l2)
		return -2;
	total_len = l1 + l2;
	ustop = (size_t)stop;
	if (ustop > total_len || start < 0 || (size_t)start > total_len)
		return -1;

	dir = (range >= 0) ? 1 : -1;
	if (dir > 0) {
		if ((size_t)range > ustop - (size_t)start)
			end_pos = (regoff_t)ustop;
		else
			end_pos = start + range;
	} else {
		if (-range > start)
			end_pos = 0;
		else
			end_pos = start + range;
	}
	if ((size_t)start > ustop && dir > 0)
		return -1;

	nregs = prog->re_nsub + 1;
	tmp_s = malloc(nregs * sizeof(regoff_t));
	tmp_e = malloc(nregs * sizeof(regoff_t));
	if (!tmp_s || !tmp_e) {
		free(tmp_s);
		free(tmp_e);
		return -2;
	}

	for (pos = start; dir > 0 ? pos <= end_pos : pos >= end_pos; pos += dir) {
		size_t upos = (size_t)pos;
		regoff_t m_end;

		if (bufp->fastmap_accurate && bufp->fastmap && !prog->can_be_null &&
		    upos < ustop) {
			unsigned char ch = char_at((const unsigned char *)string1, l1,
						   (const unsigned char *)string2, upos);
			if (!bufp->fastmap[ch])
				continue;
		}
		if (upos > ustop)
			continue;

		m_end = vm_match_at(bufp, prog,
				    (const unsigned char *)string1, l1,
				    (const unsigned char *)string2, l2,
				    upos, ustop, eff_not_bol, eff_not_eol,
				    tmp_s, tmp_e, nregs);
		if (m_end == -2) {
			free(tmp_s);
			free(tmp_e);
			return -2;
		}
		if (m_end >= 0) {
			if (store_regs(bufp, prog, regs, tmp_s, tmp_e, nregs) < 0) {
				free(tmp_s);
				free(tmp_e);
				return -2;
			}
			if (match_end_out)
				*match_end_out = m_end;
			free(tmp_s);
			free(tmp_e);
			return pos;
		}
	}

	free(tmp_s);
	free(tmp_e);
	return -1;
}

regoff_t re_search_2(struct re_pattern_buffer *bufp,
		     const char *string1, regoff_t length1,
		     const char *string2, regoff_t length2,
		     regoff_t start, regoff_t range,
		     struct re_registers *regs, regoff_t stop)
{
	if (!bufp)
		return -2;
	return gnu_search_internal(bufp, string1, length1, string2, length2,
				   start, range, regs, stop,
				   bufp->not_bol, bufp->not_eol, NULL);
}

regoff_t re_search(struct re_pattern_buffer *bufp, const char *string, regoff_t length,
		   regoff_t start, regoff_t range, struct re_registers *regs)
{
	return re_search_2(bufp, string, length, NULL, 0, start, range, regs, length);
}

regoff_t re_match_2(struct re_pattern_buffer *bufp,
		    const char *string1, regoff_t length1,
		    const char *string2, regoff_t length2,
		    regoff_t start, struct re_registers *regs, regoff_t stop)
{
	regoff_t m_end = -1;
	regoff_t pos;
	if (!bufp)
		return -2;
	pos = gnu_search_internal(bufp, string1, length1, string2, length2,
				  start, 0, regs, stop,
				  bufp->not_bol, bufp->not_eol, &m_end);
	if (pos < 0)
		return pos;
	return m_end - start;
}

regoff_t re_match(struct re_pattern_buffer *bufp, const char *string, regoff_t length,
		  regoff_t start, struct re_registers *regs)
{
	return re_match_2(bufp, string, length, NULL, 0, start, regs, length);
}

void re_set_registers(struct re_pattern_buffer *bufp, struct re_registers *regs,
		      __re_size_t num_regs, regoff_t *starts, regoff_t *ends)
{
	if (!bufp || !regs)
		return;
	if (num_regs) {
		bufp->regs_allocated = REGS_REALLOCATE;
		regs->num_regs = num_regs;
		regs->start = starts;
		regs->end = ends;
	} else {
		bufp->regs_allocated = REGS_UNALLOCATED;
		regs->num_regs = 0;
		regs->start = NULL;
		regs->end = NULL;
	}
}

hidden int __re_gnu_regexec(const regex_t *restrict preg, const char *restrict string,
			    size_t nmatch, regmatch_t pmatch[restrict], int eflags)
{
	struct re_pattern_buffer local_buf;
	struct re_registers regs;
	const char *subj = string;
	regoff_t start_off = 0, end_off = 0;
	size_t slen;
	regoff_t pos;
	size_t i;

	if (!preg || !preg->buffer || preg->used != RE_GNU_USED_TAG || !string)
		return REG_BADPAT;

	if (eflags & REG_STARTEND) {
		if (!pmatch || pmatch[0].rm_so < 0 || pmatch[0].rm_eo < pmatch[0].rm_so)
			return REG_NOMATCH;
		start_off = pmatch[0].rm_so;
		end_off = pmatch[0].rm_eo;
		subj = string + start_off;
		slen = (size_t)(end_off - start_off);
	} else {
		slen = strlen(string);
	}
	if (slen > (size_t)INT_MAX)
		return REG_ESPACE;

	local_buf = *preg;
	local_buf.regs_allocated = REGS_UNALLOCATED;
	memset(&regs, 0, sizeof(regs));

	pos = gnu_search_internal(&local_buf, subj, (regoff_t)slen, NULL, 0,
				  0, (regoff_t)slen,
				  (!local_buf.no_sub && nmatch > 0 && pmatch) ? &regs : NULL,
				  (regoff_t)slen,
				  local_buf.not_bol || ((eflags & REG_NOTBOL) != 0),
				  local_buf.not_eol || ((eflags & REG_NOTEOL) != 0),
				  NULL);
	if (pos == -2) {
		free(regs.start);
		free(regs.end);
		return REG_ESPACE;
	}
	if (pos < 0) {
		free(regs.start);
		free(regs.end);
		return REG_NOMATCH;
	}

	if (!local_buf.no_sub && nmatch > 0 && pmatch) {
		for (i = 0; i < nmatch; i++) {
			if (i < regs.num_regs && regs.start && regs.end && regs.start[i] >= 0) {
				pmatch[i].rm_so = regs.start[i] + start_off;
				pmatch[i].rm_eo = regs.end[i] + start_off;
			} else {
				pmatch[i].rm_so = -1;
				pmatch[i].rm_eo = -1;
			}
		}
	}
	free(regs.start);
	free(regs.end);
	return REG_OK;
}
