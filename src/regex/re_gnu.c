#define _GNU_SOURCE
#include <ctype.h>
#include <limits.h>
#include <regex.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "re_abi.h"

/*
 * Extended syntax-configurable bytecode regex compiler & backtracking VM
 * (re_set_syntax, re_compile_pattern, re_compile_fastmap, re_search*, re_match*).
 *
 * Resource & safety bounds:
 * - RE_GNU_INPUT_LIMIT / RE_GNU_MAX_INSNS / RE_GNU_MAX_SETS / RE_GNU_MAX_LOOPS
 *   cap compile-time memory and prevent integer overflow in relative PC offsets.
 * - RE_MAX_STEP caps runtime VM transitions to prevent catastrophic backtracking.
 * - When a pattern has neither backreferences nor bounded interval counters,
 *   vm_match_at() optionally memoizes (pc, pos) split visits so pathological
 *   NFA patterns finish in polynomial time without dropping submatch accuracy.
 */

#define RE_BYTE_COUNT       256
#define RE_SET_BYTES        (RE_BYTE_COUNT / 8)

#define RE_MAX_NEST         256
#define RE_MAX_STEP         4000000U
#define RE_GNU_INPUT_LIMIT  1024000U
#define RE_GNU_MAX_INSNS    (1U << 23)
#define RE_GNU_MAX_SETS     (1U << 20)
#define RE_GNU_MAX_NSUB     (1U << 16)
#define RE_GNU_MAX_LOOPS    (1U << 16)

/* Return codes for re_search* / re_match* / re_compile_fastmap. */
#define RE_MATCH_NOMATCH    (-1)
#define RE_MATCH_ERROR      (-2)

/* Bounds for optional (pc, pos) split-visit memoization in vm_match_at(). */
#define VM_INIT_BT_CAP      128
#define VM_INIT_UNDO_CAP    256
#define VM_MEMO_MAX_SPAN    65536U
#define VM_MEMO_MAX_INSNS   4096U
#define VM_MEMO_MAX_CELLS   262144U
#define VM_VISIT_CAP_NOSUB  1U
#define VM_VISIT_CAP_SUB    16U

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
	int32_t target; /* relative PC offset for jumps, splits, and loops */
	uint32_t id;    /* set index, capture group index, or loop slot id */
	int32_t a;      /* loop minimum count */
	int32_t b;      /* loop maximum count (-1 for unbounded) */
};

struct re_set {
	uint8_t bits[RE_SET_BYTES];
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

static inline unsigned char translate_byte(const unsigned char *tr,
                                           unsigned char c, reg_syntax_t syntax)
{
	if (tr)
		c = tr[c];
	if (syntax & RE_ICASE)
		c = (unsigned char)tolower(c);
	return c;
}

static inline int is_word_byte(unsigned char c)
{
	return isalnum(c) || c == '_';
}

static inline void set_bit(struct re_set *s, unsigned char c)
{
	s->bits[c >> 3] |= (uint8_t)(1U << (c & 7));
}

static inline int test_bit(const struct re_set *s, unsigned char c)
{
	return (s->bits[c >> 3] >> (c & 7)) & 1;
}

/* -------------------------------------------------------------------------
 * Compiler state & bounded buffer management
 * ------------------------------------------------------------------------- */

struct compiler {
	const unsigned char *pat;
	const unsigned char *end;
	reg_syntax_t syntax;
	const unsigned char *translate;
	struct re_gnu_prog *prog;
	uint32_t closed_mask; /* bitmask of completed groups \1..\9 */
	int depth;
	const char *err;
};

static int grow_array(void **ptr, size_t *cap, size_t need, size_t init_cap,
                      size_t max_cap, size_t elem_sz, const char **err_out)
{
	size_t ncap;
	void *np;

	if (need > max_cap) {
		if (err_out)
			*err_out = "Regular expression too big";
		return -1;
	}
	if (need <= *cap)
		return 0;

	ncap = *cap ? *cap : init_cap;
	while (ncap < need) {
		if (ncap > max_cap / 2) {
			ncap = max_cap;
			break;
		}
		ncap *= 2;
	}
	if (ncap > SIZE_MAX / elem_sz) {
		if (err_out)
			*err_out = "Memory exhausted";
		return -1;
	}
	np = realloc(*ptr, ncap * elem_sz);
	if (!np) {
		if (err_out)
			*err_out = "Memory exhausted";
		return -1;
	}
	*ptr = np;
	*cap = ncap;
	return 0;
}

static int ensure_insns(struct compiler *c, size_t need)
{
	void *buf = c->prog->insns;
	if (grow_array(&buf, &c->prog->capinsns, need, 64, RE_GNU_MAX_INSNS,
	               sizeof(struct re_insn), &c->err) < 0)
		return -1;
	c->prog->insns = buf;
	return 0;
}

static int emit(struct compiler *c, unsigned char op, unsigned char ch,
                int32_t target, uint32_t id, int32_t a, int32_t b)
{
	struct re_gnu_prog *p = c->prog;
	if (p->ninsns >= RE_GNU_MAX_INSNS || ensure_insns(c, p->ninsns + 1) < 0)
		return -1;
	p->insns[p->ninsns] = (struct re_insn){
		.op = op, .ch = ch, .target = target, .id = id, .a = a, .b = b
	};
	return (int)p->ninsns++;
}

static int alloc_set(struct compiler *c)
{
	struct re_gnu_prog *p = c->prog;
	void *buf = p->sets;

	if (p->nsets >= RE_GNU_MAX_SETS) {
		c->err = "Regular expression too big";
		return -1;
	}
	if (grow_array(&buf, &p->capsets, p->nsets + 1, 8, RE_GNU_MAX_SETS,
	               sizeof(struct re_set), &c->err) < 0)
		return -1;
	p->sets = buf;
	memset(&p->sets[p->nsets], 0, sizeof(struct re_set));
	return (int)p->nsets++;
}

/* -------------------------------------------------------------------------
 * Syntax-flag token predicates
 * ------------------------------------------------------------------------- */

static int check_alt_sep(const struct compiler *c, const unsigned char *p,
                         size_t *sep_len)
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
		if (*p == '\\' && p + 1 < c->end && p[1] == '|' &&
		    !(c->syntax & RE_NO_BK_VBAR)) {
			*sep_len = 2;
			return 1;
		}
	}
	return 0;
}

static int match_open_paren(const struct compiler *c, const unsigned char *p,
                            size_t *tok_len)
{
	if (p >= c->end)
		return 0;
	if (c->syntax & RE_NO_BK_PARENS) {
		if (*p == '(') {
			*tok_len = 1;
			return 1;
		}
	} else if (*p == '\\' && p + 1 < c->end && p[1] == '(') {
		*tok_len = 2;
		return 1;
	}
	return 0;
}

static int match_close_paren(const struct compiler *c, const unsigned char *p,
                             size_t *tok_len)
{
	if (p >= c->end)
		return 0;
	if (c->syntax & RE_NO_BK_PARENS) {
		if (*p == ')') {
			*tok_len = 1;
			return 1;
		}
	} else if (*p == '\\' && p + 1 < c->end && p[1] == ')') {
		*tok_len = 2;
		return 1;
	}
	return 0;
}

static int is_branch_delim(const struct compiler *c, const unsigned char *p)
{
	size_t len = 0;

	if (p >= c->end || check_alt_sep(c, p, &len))
		return 1;
	if (match_close_paren(c, p, &len)) {
		/* Unmatched unescaped ')' is ordinary at top level when requested. */
		if (len == 1 && c->depth == 0 && (c->syntax & RE_UNMATCHED_RIGHT_PAREN_ORD))
			return 0;
		return 1;
	}
	return 0;
}

static int match_plus_qm(const struct compiler *c, const unsigned char *p,
                         unsigned char *op_out, size_t *tok_len)
{
	if (p >= c->end || (c->syntax & RE_LIMITED_OPS))
		return 0;
	if (c->syntax & RE_BK_PLUS_QM) {
		if (*p == '\\' && p + 1 < c->end && (p[1] == '+' || p[1] == '?')) {
			*op_out = p[1];
			*tok_len = 2;
			return 1;
		}
	} else if (*p == '+' || *p == '?') {
		*op_out = *p;
		*tok_len = 1;
		return 1;
	}
	return 0;
}

static int match_open_brace(const struct compiler *c, const unsigned char *p,
                            size_t *tok_len)
{
	if (p >= c->end || !(c->syntax & RE_INTERVALS))
		return 0;
	if (c->syntax & RE_NO_BK_BRACES) {
		if (*p == '{') {
			*tok_len = 1;
			return 1;
		}
	} else if (*p == '\\' && p + 1 < c->end && p[1] == '{') {
		*tok_len = 2;
		return 1;
	}
	return 0;
}

static int is_quantifier_peek(const struct compiler *c, const unsigned char *p)
{
	unsigned char qop;
	size_t len;

	if (p >= c->end)
		return 0;
	return *p == '*' ||
	       match_plus_qm(c, p, &qop, &len) ||
	       match_open_brace(c, p, &len);
}

/* -------------------------------------------------------------------------
 * Bracket expression & interval parsers
 * ------------------------------------------------------------------------- */

static int match_cclass(const unsigned char *name, size_t nlen, struct re_set *s)
{
	static const struct {
		char name[7];
		uint8_t len;
		int (*fn)(int);
	} classes[] = {
		{ "alnum",  5, isalnum  },
		{ "alpha",  5, isalpha  },
		{ "blank",  5, isblank  },
		{ "cntrl",  5, iscntrl  },
		{ "digit",  5, isdigit  },
		{ "graph",  5, isgraph  },
		{ "lower",  5, islower  },
		{ "print",  5, isprint  },
		{ "punct",  5, ispunct  },
		{ "space",  5, isspace  },
		{ "upper",  5, isupper  },
		{ "xdigit", 6, isxdigit },
	};

	for (size_t k = 0; k < sizeof(classes) / sizeof(classes[0]); k++) {
		if (nlen == classes[k].len && memcmp(name, classes[k].name, nlen) == 0) {
			for (int i = 0; i < RE_BYTE_COUNT; i++) {
				if (classes[k].fn(i))
					set_bit(s, (unsigned char)i);
			}
			return 0;
		}
	}
	return -1;
}

static void finalize_set(struct re_set *s, const unsigned char *tr,
                         reg_syntax_t syntax, int neg)
{
	if (tr || (syntax & RE_ICASE)) {
		struct re_set out;
		memset(&out, 0, sizeof(out));
		for (int i = 0; i < RE_BYTE_COUNT; i++) {
			if (test_bit(s, (unsigned char)i))
				set_bit(&out, translate_byte(tr, (unsigned char)i, syntax));
		}
		*s = out;
	}
	if (neg) {
		for (int i = 0; i < RE_SET_BYTES; i++)
			s->bits[i] = (uint8_t)~s->bits[i];
		if (syntax & RE_HAT_LISTS_NOT_NEWLINE) {
			unsigned char nl = translate_byte(tr, '\n', syntax);
			s->bits[nl >> 3] &= (uint8_t)~(1U << (nl & 7));
		}
	}
}

/* Parses [.x.] or [=x=] single-character collating symbol starting at *pp == '['. */
static int parse_collating_elem(struct compiler *c, const unsigned char **pp,
                                unsigned char *ch_out)
{
	const unsigned char *p = *pp;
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
	*ch_out = p[2];
	*pp = q + 2;
	return 0;
}

static int parse_bracket(struct compiler *c, const unsigned char **pp)
{
	const unsigned char *p = *pp + 1;
	int neg = 0, first = 1, has_prev = 0;
	unsigned char prev_ch = 0;
	int set_idx = alloc_set(c);
	struct re_set raw;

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
			if (++p >= c->end) {
				c->err = "Unmatched [ or [^";
				return -1;
			}
			ch = *p++;
			set_bit(&raw, ch);
			has_prev = 1;
			prev_ch = ch;
			continue;
		}

		if (*p == '[' && p + 1 < c->end) {
			if (p[1] == ':' && (c->syntax & RE_CHAR_CLASSES)) {
				const unsigned char *q = p + 2;
				while (q + 1 < c->end && !(q[0] == ':' && q[1] == ']'))
					q++;
				if (q + 1 >= c->end) {
					c->err = "Unmatched [ or [^";
					return -1;
				}
				if (match_cclass(p + 2, (size_t)(q - (p + 2)), &raw) < 0) {
					c->err = "Invalid character class name";
					return -1;
				}
				p = q + 2;
				has_prev = 0;
				continue;
			}
			if (p[1] == '.' || p[1] == '=') {
				if (parse_collating_elem(c, &p, &ch) < 0)
					return -1;
				set_bit(&raw, ch);
				has_prev = 1;
				prev_ch = ch;
				continue;
			}
		}

		if (*p == '-' && has_prev && p + 1 < c->end && p[1] != ']') {
			unsigned char end_ch;
			p++;
			if (*p == '\\' && (c->syntax & RE_BACKSLASH_ESCAPE_IN_LISTS)) {
				if (++p >= c->end) {
					c->err = "Unmatched [ or [^";
					return -1;
				}
				end_ch = *p++;
			} else if (*p == '[' && p + 1 < c->end && (p[1] == '.' || p[1] == '=')) {
				if (parse_collating_elem(c, &p, &end_ch) < 0)
					return -1;
			} else {
				end_ch = *p++;
			}
			if (prev_ch > end_ch) {
				if (c->syntax & RE_NO_EMPTY_RANGES) {
					c->err = "Invalid range end";
					return -1;
				}
			} else {
				for (int k = prev_ch; k <= end_ch; k++)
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
	size_t brace_len;
	int bk = !(c->syntax & RE_NO_BK_BRACES);
	unsigned long m = 0, n = 0;
	int has_comma = 0, has_n = 0;

	if (!match_open_brace(c, p, &brace_len))
		return 0;
	p += brace_len;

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

/* -------------------------------------------------------------------------
 * Recursive-descent sequence & alternation compiler
 * ------------------------------------------------------------------------- */

static int parse_alt(struct compiler *c, const unsigned char **pp);

static int emit_literal(struct compiler *c, unsigned char raw_ch)
{
	unsigned char tc = translate_byte(c->translate, raw_ch, c->syntax);
	return emit(c, OP_CHAR, tc, 0, 0, 0, 0);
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

	p->insns[start_pc] = (struct re_insn){
		.op = OP_LOOP_PREP, .id = (uint32_t)loop_id
	};
	p->insns[start_pc + 1] = (struct re_insn){
		.op = OP_LOOP_STEP, .target = (int32_t)(body_len + 2),
		.id = (uint32_t)loop_id, .a = qmin, .b = qmax
	};
	return emit(c, OP_LOOP_END, 0, -(int32_t)(body_len + 1),
	            (uint32_t)loop_id, qmin, qmax) < 0 ? -1 : 0;
}

static int parse_group(struct compiler *c, const unsigned char **pp, size_t open_len)
{
	const unsigned char *p = *pp + open_len;
	size_t close_len = 0;
	size_t grp_id;

	if (c->depth >= RE_MAX_NEST || c->prog->re_nsub >= RE_GNU_MAX_NSUB) {
		c->err = "Regular expression too big";
		return -1;
	}
	grp_id = ++c->prog->re_nsub;
	if (emit(c, OP_SAVE_START, 0, 0, (uint32_t)grp_id, 0, 0) < 0)
		return -1;

	c->depth++;
	if (parse_alt(c, &p) < 0) {
		c->depth--;
		return -1;
	}
	c->depth--;

	if (!match_close_paren(c, p, &close_len)) {
		c->err = "Unmatched ( or \\(";
		return -1;
	}
	p += close_len;
	if (emit(c, OP_SAVE_END, 0, 0, (uint32_t)grp_id, 0, 0) < 0)
		return -1;
	if (grp_id >= 1 && grp_id <= 9)
		c->closed_mask |= (1U << grp_id);
	*pp = p;
	return 0;
}

/* Parses a non-quantifier, non-paren '\x' sequence; sets *is_anchor_out = 1 for assertions. */
static int parse_backslash_atom(struct compiler *c, const unsigned char **pp,
                                int *is_anchor_out)
{
	const unsigned char *p = *pp;
	unsigned char nc;

	*is_anchor_out = 0;
	if (p + 1 >= c->end) {
		c->err = "Trailing backslash";
		return -1;
	}
	nc = p[1];

	if (!(c->syntax & RE_NO_BK_REFS) && nc >= '1' && nc <= '9') {
		uint32_t ref = (uint32_t)(nc - '0');
		if (!(c->closed_mask & (1U << ref))) {
			c->err = "Invalid back reference";
			return -1;
		}
		*pp = p + 2;
		c->prog->has_backrefs = 1;
		return emit(c, OP_BACKREF, 0, 0, ref, 0, 0);
	}

	if (!(c->syntax & RE_NO_GNU_OPS)) {
		int op = -1, anchor = 0;
		switch (nc) {
		case '<':  op = OP_WORDBEG;      anchor = 1; break;
		case '>':  op = OP_WORDEND;      anchor = 1; break;
		case 'b':  op = OP_WORDBOUND;    anchor = 1; break;
		case 'B':  op = OP_NOTWORDBOUND; anchor = 1; break;
		case '`':  op = OP_BEGBUF;       anchor = 1; break;
		case '\'': op = OP_ENDBUF;       anchor = 1; break;
		case 'w':  op = OP_WORDCHAR;     break;
		case 'W':  op = OP_NOTWORDCHAR;  break;
		case 's':  op = OP_SPACE;        break;
		case 'S':  op = OP_NOTSPACE;     break;
		default:   break;
		}
		if (op >= 0) {
			*pp = p + 2;
			*is_anchor_out = anchor;
			return emit(c, (unsigned char)op, 0, 0, 0, 0, 0);
		}
	}

	*pp = p + 2;
	return emit_literal(c, nc);
}

static int parse_quantifiers(struct compiler *c, const unsigned char **pp,
                             int *have_prev, int *prev_is_quant,
                             size_t *prev_start, int *at_branch_start)
{
	const unsigned char *p = *pp;

	for (;;) {
		const unsigned char *tok_p = p;
		int qmin = 0, qmax = -1, is_q = 0;
		unsigned char qop = 0;
		size_t qlen = 0;

		if (p >= c->end)
			break;
		if (*p == '*') {
			qmin = 0;
			qmax = -1;
			p++;
			is_q = 1;
		} else if (match_plus_qm(c, p, &qop, &qlen)) {
			p += qlen;
			qmin = (qop == '+') ? 1 : 0;
			qmax = (qop == '+') ? -1 : 1;
			is_q = 1;
		} else {
			int iv = parse_interval(c, &p, &qmin, &qmax);
			if (iv < 0)
				return -1;
			if (iv > 0) {
				is_q = 1;
			} else if (match_open_brace(c, p, &qlen)) {
				/* Invalid interval treated as literal '{' under RE_INVALID_INTERVAL_ORD. */
				size_t atom_start = c->prog->ninsns;
				p += qlen;
				if (emit_literal(c, '{') < 0)
					return -1;
				*have_prev = 1;
				*prev_is_quant = 0;
				*prev_start = atom_start;
				*at_branch_start = 0;
				continue;
			}
		}

		if (!is_q)
			break;

		if (!*have_prev) {
			/* RE_CONTEXT_INDEP_OPS without RE_CONTEXT_INVALID_OPS: treat starter as literal. */
			unsigned char lit = (*tok_p == '\\' && tok_p + 1 < c->end) ? tok_p[1] : *tok_p;
			size_t atom_start = c->prog->ninsns;
			p = tok_p + ((*tok_p == '\\') ? 2 : 1);
			if (emit_literal(c, lit) < 0)
				return -1;
			*have_prev = 1;
			*prev_is_quant = 0;
			*prev_start = atom_start;
			*at_branch_start = 0;
			break;
		}

		if (*prev_is_quant &&
		    (c->syntax & (RE_CONTEXT_INVALID_DUP | RE_CONTEXT_INVALID_OPS))) {
			c->err = "Invalid preceding regular expression";
			return -1;
		}
		*prev_is_quant = 1;
		if (wrap_loop(c, *prev_start, qmin, qmax) < 0)
			return -1;
	}

	*pp = p;
	return 0;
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
		size_t tok_len = 0;
		int did_atom = 0, did_anchor = 0;

		if (!have_prev && is_quantifier_peek(c, p)) {
			if (!(c->syntax & RE_CONTEXT_INDEP_OPS)) {
				if (*p == '\\' && ++p >= c->end) {
					c->err = "Trailing backslash";
					return -1;
				}
				if (emit_literal(c, *p++) < 0)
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

		if (match_open_paren(c, p, &tok_len)) {
			if (parse_group(c, &p, tok_len) < 0)
				return -1;
			did_atom = 1;
		} else if (match_close_paren(c, p, &tok_len)) {
			unsigned char ch = (tok_len == 2) ? p[1] : p[0];
			p += tok_len;
			if (emit_literal(c, ch) < 0)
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
		           ((c->syntax & RE_CONTEXT_INDEP_ANCHORS) ||
		            is_branch_delim(c, p + 1))) {
			p++;
			if (emit(c, OP_EOL, 0, 0, 0, 0, 0) < 0)
				return -1;
			did_anchor = 1;
		} else if (!is_quantifier_peek(c, p)) {
			if (*p == '\\') {
				if (parse_backslash_atom(c, &p, &did_anchor) < 0)
					return -1;
				did_atom = !did_anchor;
			} else {
				if (emit_literal(c, *p++) < 0)
					return -1;
				did_atom = 1;
			}
		}

		if (did_anchor) {
			have_prev = 0;
			prev_is_quant = 0;
			prev_start = atom_start;
			at_branch_start = 0;
			continue;
		}

		if (did_atom) {
			have_prev = 1;
			prev_is_quant = 0;
			prev_start = atom_start;
			at_branch_start = 0;
		}

		if (parse_quantifiers(c, &p, &have_prev, &prev_is_quant,
		                      &prev_start, &at_branch_start) < 0)
			return -1;
	}

	*pp = p;
	return 0;
}

static int parse_alt(struct compiler *c, const unsigned char **pp)
{
	const unsigned char *p = *pp;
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
			/* Prepend OP_SPLIT before current branch and append OP_JUMP to end. */
			size_t branch_len = c->prog->ninsns - branch_start;
			void *jbuf = jmp_pcs;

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
			c->prog->insns[branch_start] = (struct re_insn){ .op = OP_SPLIT };
			split_pc = (int)branch_start;

			if (grow_array(&jbuf, &capjmps, njmps + 1, 4, RE_GNU_MAX_INSNS,
			               sizeof(*jmp_pcs), &c->err) < 0) {
				rc = -1;
				goto out;
			}
			jmp_pcs = jbuf;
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
		for (size_t i = 0; i < njmps; i++)
			c->prog->insns[jmp_pcs[i]].target = (int32_t)(end_pc - jmp_pcs[i]);
	}
	*pp = p;

out:
	free(jmp_pcs);
	return rc;
}

/* -------------------------------------------------------------------------
 * Static epsilon-closure walk for nullability & 256-byte fastmap
 * ------------------------------------------------------------------------- */

struct walk_stk {
	size_t *stk;
	uint8_t *vis;
	size_t n;
	size_t cap;
	size_t top;
};

static inline void walk_push(struct walk_stk *ws, size_t target)
{
	if (target < ws->n && !ws->vis[target] && ws->top < ws->cap) {
		ws->vis[target] = 1;
		ws->stk[ws->top++] = target;
	}
}

static inline void walk_push_rel(struct walk_stk *ws, size_t pc, int32_t rel)
{
	ssize_t target = (ssize_t)pc + (ssize_t)rel;
	if (target >= 0)
		walk_push(ws, (size_t)target);
}

static void walk_nullable_and_fastmap(const struct re_gnu_prog *prog,
                                      const unsigned char *tr,
                                      char *fastmap, int *nullable_out)
{
	size_t n = prog->ninsns;
	size_t cap = n ? n : 1;
	struct walk_stk ws = {
		.vis = calloc(cap, 1),
		.stk = malloc(cap * sizeof(size_t)),
		.n = n,
		.cap = cap,
		.top = 0,
	};
	int can_null = 0;

	if (fastmap)
		memset(fastmap, 0, RE_BYTE_COUNT);
	if (!ws.vis || !ws.stk) {
		if (fastmap)
			memset(fastmap, 1, RE_BYTE_COUNT);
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
				for (int i = 0; i < RE_BYTE_COUNT; i++) {
					if (translate_byte(tr, (unsigned char)i, prog->syntax) == in->ch)
						fastmap[i] = 1;
				}
			}
			break;
		case OP_ANY:
			if (fastmap) {
				for (int i = 0; i < RE_BYTE_COUNT; i++) {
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
				for (int i = 0; i < RE_BYTE_COUNT; i++) {
					if (test_bit(s, translate_byte(tr, (unsigned char)i, prog->syntax)))
						fastmap[i] = 1;
				}
			}
			break;
		case OP_WORDCHAR:
		case OP_NOTWORDCHAR:
			if (fastmap) {
				int want = (in->op == OP_WORDCHAR);
				for (int i = 0; i < RE_BYTE_COUNT; i++) {
					if (!!is_word_byte((unsigned char)i) == want)
						fastmap[i] = 1;
				}
			}
			break;
		case OP_SPACE:
		case OP_NOTSPACE:
			if (fastmap) {
				int want = (in->op == OP_SPACE);
				for (int i = 0; i < RE_BYTE_COUNT; i++) {
					if (!!isspace(i) == want)
						fastmap[i] = 1;
				}
			}
			break;
		case OP_BACKREF:
			if (fastmap)
				memset(fastmap, 1, RE_BYTE_COUNT);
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
				memset(fastmap, 1, RE_BYTE_COUNT);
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
		case OP_LOOP_END:
			walk_push(&ws, pc + 1);
			walk_push_rel(&ws, pc, in->target);
			break;
		case OP_LOOP_STEP:
			if (in->a == 0)
				walk_push_rel(&ws, pc, in->target);
			if (in->b != 0)
				walk_push(&ws, pc + 1);
			break;
		}
	}

	if (fastmap && can_null)
		memset(fastmap, 1, RE_BYTE_COUNT);
	if (nullable_out)
		*nullable_out = can_null;
	free(ws.vis);
	free(ws.stk);
}

/* -------------------------------------------------------------------------
 * Public compilation & fastmap entry points
 * ------------------------------------------------------------------------- */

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
		return RE_MATCH_ERROR;
	prog = (struct re_gnu_prog *)bufp->buffer;
	if (prog->magic != (uintptr_t)RE_GNU_USED_TAG)
		return RE_MATCH_ERROR;
	walk_nullable_and_fastmap(prog, bufp->translate, bufp->fastmap, NULL);
	bufp->fastmap_accurate = 1;
	return 0;
}

/* -------------------------------------------------------------------------
 * Split-string backtracking VM & register management
 * ------------------------------------------------------------------------- */

static inline unsigned char char_at(const unsigned char *s1, size_t l1,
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

struct re_vm {
	struct bt_frame *bt;
	size_t bt_len;
	size_t bt_cap;
	struct undo_rec *undo;
	size_t undo_len;
	size_t undo_cap;
	regoff_t *cur_s;
	regoff_t *cur_e;
	regoff_t *best_s;
	regoff_t *best_e;
	regoff_t *loop_cnt;
	regoff_t *loop_enter;
	uint8_t *visits;
};

static inline int vm_push_undo(struct re_vm *vm, unsigned char kind,
                               uint32_t idx, regoff_t prev)
{
	if (vm->undo_len >= vm->undo_cap) {
		size_t ncap = vm->undo_cap * 2;
		struct undo_rec *nu;
		if (ncap <= vm->undo_cap || ncap > SIZE_MAX / sizeof(*nu))
			return -1;
		nu = realloc(vm->undo, ncap * sizeof(*nu));
		if (!nu)
			return -1;
		vm->undo = nu;
		vm->undo_cap = ncap;
	}
	vm->undo[vm->undo_len++] = (struct undo_rec){ kind, idx, prev };
	return 0;
}

static inline int vm_push_bt(struct re_vm *vm, size_t pc, size_t pos)
{
	if (vm->bt_len >= vm->bt_cap) {
		size_t ncap = vm->bt_cap * 2;
		struct bt_frame *nb;
		if (ncap <= vm->bt_cap || ncap > SIZE_MAX / sizeof(*nb))
			return -1;
		nb = realloc(vm->bt, ncap * sizeof(*nb));
		if (!nb)
			return -1;
		vm->bt = nb;
		vm->bt_cap = ncap;
	}
	vm->bt[vm->bt_len++] = (struct bt_frame){ pc, pos, vm->undo_len };
	return 0;
}

static int better_regs(size_t nregs, const regoff_t *s_new, const regoff_t *e_new,
                       const regoff_t *s_best, const regoff_t *e_best)
{
	for (size_t i = 1; i < nregs; i++) {
		regoff_t len_new = (s_new[i] >= 0 && e_new[i] >= s_new[i])
			? (e_new[i] - s_new[i]) : -1;
		regoff_t len_best = (s_best[i] >= 0 && e_best[i] >= s_best[i])
			? (e_best[i] - s_best[i]) : -1;
		if (len_new != len_best)
			return len_new > len_best;
	}
	return 0;
}

/* Returns matched end offset >= start, RE_MATCH_NOMATCH (-1), or RE_MATCH_ERROR (-2). */
static regoff_t vm_match_at(const struct re_pattern_buffer *bufp,
                            const struct re_gnu_prog *prog,
                            const unsigned char *s1, size_t l1,
                            const unsigned char *s2, size_t l2,
                            size_t start, size_t stop,
                            int eff_not_bol, int eff_not_eol,
                            regoff_t *out_s, regoff_t *out_e, size_t nregs)
{
	size_t total_len = l1 + l2;
	size_t ninsns = prog->ninsns;
	size_t nloops = prog->nloops;
	size_t reg_slots = nregs ? nregs : 1;
	struct re_vm vm = {
		.bt = malloc(VM_INIT_BT_CAP * sizeof(*vm.bt)),
		.bt_cap = VM_INIT_BT_CAP,
		.undo = malloc(VM_INIT_UNDO_CAP * sizeof(*vm.undo)),
		.undo_cap = VM_INIT_UNDO_CAP,
		.cur_s = malloc(reg_slots * sizeof(regoff_t)),
		.cur_e = malloc(reg_slots * sizeof(regoff_t)),
		.best_s = malloc(reg_slots * sizeof(regoff_t)),
		.best_e = malloc(reg_slots * sizeof(regoff_t)),
		.loop_cnt = nloops ? calloc(nloops, sizeof(regoff_t)) : NULL,
		.loop_enter = nloops ? malloc(nloops * sizeof(regoff_t)) : NULL,
	};
	uint8_t visit_cap = (nregs <= 1) ? VM_VISIT_CAP_NOSUB : VM_VISIT_CAP_SUB;
	regoff_t best_end = RE_MATCH_NOMATCH;
	regoff_t res = RE_MATCH_NOMATCH;
	size_t pc = 0, pos = start;
	uint32_t steps = 0;

	if (!vm.bt || !vm.undo || !vm.cur_s || !vm.cur_e || !vm.best_s || !vm.best_e ||
	    (nloops && (!vm.loop_cnt || !vm.loop_enter)))
		goto oom;

	for (size_t i = 0; i < nregs; i++) {
		vm.cur_s[i] = vm.cur_e[i] = -1;
		vm.best_s[i] = vm.best_e[i] = -1;
	}
	for (size_t i = 0; i < nloops; i++)
		vm.loop_enter[i] = -1;

	/*
	 * When transition behavior depends only on (pc, pos), memoize split visits
	 * to avoid exponential re-exploration. Allow up to VM_VISIT_CAP_SUB visits
	 * when tracking submatches so POSIX longest-submatch ties still resolve.
	 */
	if (!prog->has_backrefs && !prog->has_bounded_loops && stop >= start &&
	    (stop - start + 1) <= VM_MEMO_MAX_SPAN && ninsns <= VM_MEMO_MAX_INSNS) {
		size_t span = stop - start + 1;
		if (ninsns <= SIZE_MAX / span) {
			size_t cells = ninsns * span;
			if (cells <= VM_MEMO_MAX_CELLS)
				vm.visits = calloc(cells, 1);
		}
	}

	if (nregs > 0)
		vm.cur_s[0] = (regoff_t)start;

	for (;;) {
		int backtrack = 0;

		if (++steps > RE_MAX_STEP)
			break;

		while (pc < ninsns) {
			const struct re_insn *in = &prog->insns[pc];

			if (vm.visits && (in->op == OP_SPLIT || in->op == OP_LOOP_STEP)) {
				size_t m_idx = pc * (stop - start + 1) + (pos - start);
				if (vm.visits[m_idx] >= visit_cap) {
					backtrack = 1;
					break;
				}
				vm.visits[m_idx]++;
			}

			switch (in->op) {
			case OP_END: {
				regoff_t end_off = (regoff_t)pos;
				if (nregs > 0)
					vm.cur_e[0] = end_off;
				if (end_off > best_end ||
				    (end_off == best_end && nregs > 1 &&
				     better_regs(nregs, vm.cur_s, vm.cur_e, vm.best_s, vm.best_e))) {
					best_end = end_off;
					if (nregs > 0) {
						memcpy(vm.best_s, vm.cur_s, nregs * sizeof(regoff_t));
						memcpy(vm.best_e, vm.cur_e, nregs * sizeof(regoff_t));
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
			case OP_WORDBEG:
			case OP_WORDEND:
			case OP_WORDBOUND:
			case OP_NOTWORDBOUND: {
				int prev_w = (pos > 0) ? is_word_byte(char_at(s1, l1, s2, pos - 1)) : 0;
				int curr_w = (pos < total_len) ? is_word_byte(char_at(s1, l1, s2, pos)) : 0;
				int ok = (in->op == OP_WORDBEG)    ? (!prev_w && curr_w) :
				         (in->op == OP_WORDEND)    ? (prev_w && !curr_w) :
				         (in->op == OP_WORDBOUND)  ? (prev_w != curr_w) :
				                                     (prev_w == curr_w);
				if (!ok) { backtrack = 1; break; }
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
				if (g >= nregs || vm.cur_s[g] < 0 || vm.cur_e[g] < vm.cur_s[g]) {
					backtrack = 1;
					break;
				}
				rs = (size_t)vm.cur_s[g];
				re = (size_t)vm.cur_e[g];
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
					if (vm_push_undo(&vm, UNDO_REG_START, g, vm.cur_s[g]) < 0 ||
					    vm_push_undo(&vm, UNDO_REG_END, g, vm.cur_e[g]) < 0)
						goto oom;
					vm.cur_s[g] = (regoff_t)pos;
					vm.cur_e[g] = -1;
				}
				pc++;
				break;
			}
			case OP_SAVE_END: {
				uint32_t g = in->id;
				if (g < nregs) {
					if (vm_push_undo(&vm, UNDO_REG_END, g, vm.cur_e[g]) < 0)
						goto oom;
					vm.cur_e[g] = (regoff_t)pos;
				}
				pc++;
				break;
			}
			case OP_JUMP:
				pc = (size_t)((ssize_t)pc + in->target);
				break;
			case OP_SPLIT:
				if (vm_push_bt(&vm, (size_t)((ssize_t)pc + in->target), pos) < 0)
					goto oom;
				pc++;
				break;
			case OP_LOOP_PREP: {
				uint32_t lid = in->id;
				if (vm_push_undo(&vm, UNDO_LOOP_CNT, lid, vm.loop_cnt[lid]) < 0 ||
				    vm_push_undo(&vm, UNDO_LOOP_ENTER, lid, vm.loop_enter[lid]) < 0)
					goto oom;
				vm.loop_cnt[lid] = 0;
				vm.loop_enter[lid] = -1;
				pc++;
				break;
			}
			case OP_LOOP_STEP: {
				uint32_t lid = in->id;
				int32_t minc = in->a;
				int32_t maxc = in->b;
				size_t after_pc = (size_t)((ssize_t)pc + in->target);

				if (maxc >= 0 && vm.loop_cnt[lid] >= maxc) {
					pc = after_pc;
					break;
				}
				if (vm.loop_cnt[lid] >= minc) {
					if (vm_push_bt(&vm, after_pc, pos) < 0)
						goto oom;
				}
				if (vm_push_undo(&vm, UNDO_LOOP_ENTER, lid, vm.loop_enter[lid]) < 0)
					goto oom;
				vm.loop_enter[lid] = (regoff_t)pos;
				pc++;
				break;
			}
			case OP_LOOP_END: {
				uint32_t lid = in->id;
				int32_t minc = in->a;
				if (vm_push_undo(&vm, UNDO_LOOP_CNT, lid, vm.loop_cnt[lid]) < 0)
					goto oom;
				vm.loop_cnt[lid]++;
				/* Break zero-length loop iterations once min count is satisfied. */
				if (vm.loop_cnt[lid] > minc && (regoff_t)pos == vm.loop_enter[lid])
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

		if (vm.bt_len == 0)
			break;

		{
			struct bt_frame f = vm.bt[--vm.bt_len];
			while (vm.undo_len > f.undo_mark) {
				struct undo_rec r = vm.undo[--vm.undo_len];
				switch (r.kind) {
				case UNDO_REG_START:  vm.cur_s[r.idx] = r.prev; break;
				case UNDO_REG_END:    vm.cur_e[r.idx] = r.prev; break;
				case UNDO_LOOP_CNT:   vm.loop_cnt[r.idx] = r.prev; break;
				case UNDO_LOOP_ENTER: vm.loop_enter[r.idx] = r.prev; break;
				}
			}
			pc = f.pc;
			pos = f.pos;
		}
	}

	if (best_end >= 0 && out_s && out_e && nregs > 0) {
		memcpy(out_s, vm.best_s, nregs * sizeof(regoff_t));
		memcpy(out_e, vm.best_e, nregs * sizeof(regoff_t));
	}
	res = best_end;
	goto cleanup;

oom:
	res = RE_MATCH_ERROR;

cleanup:
	free(vm.bt);
	free(vm.undo);
	free(vm.cur_s);
	free(vm.cur_e);
	free(vm.best_s);
	free(vm.best_e);
	free(vm.loop_cnt);
	free(vm.loop_enter);
	free(vm.visits);
	return res;
}

static int store_regs(struct re_pattern_buffer *bufp, const struct re_gnu_prog *prog,
                      struct re_registers *regs, const regoff_t *s, const regoff_t *e,
                      size_t nmatch_regs)
{
	__re_size_t need = (__re_size_t)(prog->re_nsub + 1);
	__re_size_t alloc_n = need < RE_NREGS ? RE_NREGS : need;

	if (!regs || bufp->no_sub)
		return 0;

	if (bufp->regs_allocated == REGS_UNALLOCATED) {
		regoff_t *ns = malloc(alloc_n * sizeof(regoff_t));
		regoff_t *ne = malloc(alloc_n * sizeof(regoff_t));
		if (!ns || !ne) {
			free(ns);
			free(ne);
			return RE_MATCH_ERROR;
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
				return RE_MATCH_ERROR;
			regs->start = ns;
			ne = realloc(regs->end, alloc_n * sizeof(regoff_t));
			if (!ne)
				return RE_MATCH_ERROR;
			regs->end = ne;
			regs->num_regs = alloc_n;
		}
	}

	if (!regs->start || !regs->end)
		return 0;

	for (__re_size_t i = 0; i < regs->num_regs; i++) {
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
	size_t l1, l2, total_len, ustop, nregs;
	regoff_t *tmp_s, *tmp_e;
	regoff_t dir, pos, end_pos;
	regoff_t rc = RE_MATCH_NOMATCH;

	if (!bufp || !bufp->buffer || bufp->used != RE_GNU_USED_TAG)
		return RE_MATCH_ERROR;
	prog = (struct re_gnu_prog *)bufp->buffer;
	if (prog->magic != (uintptr_t)RE_GNU_USED_TAG)
		return RE_MATCH_ERROR;
	if (length1 < 0 || length2 < 0 || stop < 0)
		return RE_MATCH_NOMATCH;

	l1 = (size_t)length1;
	l2 = (size_t)length2;
	if (l1 > (size_t)INT_MAX - l2)
		return RE_MATCH_ERROR;
	total_len = l1 + l2;
	ustop = (size_t)stop;
	if (ustop > total_len || start < 0 || (size_t)start > total_len)
		return RE_MATCH_NOMATCH;

	dir = (range >= 0) ? 1 : -1;
	if (dir > 0) {
		if ((size_t)start > ustop)
			return RE_MATCH_NOMATCH;
		end_pos = ((size_t)range > ustop - (size_t)start)
			? (regoff_t)ustop : (start + range);
	} else {
		end_pos = (-range > start) ? 0 : (start + range);
	}

	nregs = prog->re_nsub + 1;
	tmp_s = malloc(nregs * sizeof(regoff_t));
	tmp_e = malloc(nregs * sizeof(regoff_t));
	if (!tmp_s || !tmp_e) {
		free(tmp_s);
		free(tmp_e);
		return RE_MATCH_ERROR;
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
		if (m_end == RE_MATCH_ERROR) {
			rc = RE_MATCH_ERROR;
			break;
		}
		if (m_end >= 0) {
			if (store_regs(bufp, prog, regs, tmp_s, tmp_e, nregs) < 0) {
				rc = RE_MATCH_ERROR;
				break;
			}
			if (match_end_out)
				*match_end_out = m_end;
			rc = pos;
			break;
		}
	}

	free(tmp_s);
	free(tmp_e);
	return rc;
}

regoff_t re_search_2(struct re_pattern_buffer *bufp,
                     const char *string1, regoff_t length1,
                     const char *string2, regoff_t length2,
                     regoff_t start, regoff_t range,
                     struct re_registers *regs, regoff_t stop)
{
	if (!bufp)
		return RE_MATCH_ERROR;
	return gnu_search_internal(bufp, string1, length1, string2, length2,
	                           start, range, regs, stop,
	                           bufp->not_bol, bufp->not_eol, NULL);
}

regoff_t re_search(struct re_pattern_buffer *bufp, const char *string,
                   regoff_t length, regoff_t start, regoff_t range,
                   struct re_registers *regs)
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
		return RE_MATCH_ERROR;
	pos = gnu_search_internal(bufp, string1, length1, string2, length2,
	                          start, 0, regs, stop,
	                          bufp->not_bol, bufp->not_eol, &m_end);
	return (pos < 0) ? pos : (m_end - start);
}

regoff_t re_match(struct re_pattern_buffer *bufp, const char *string,
                  regoff_t length, regoff_t start, struct re_registers *regs)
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

/* Bridge for POSIX regexec() called on an re_compile_pattern() buffer. */
hidden int __re_gnu_regexec(const regex_t *restrict preg,
                            const char *restrict string, size_t nmatch,
                            regmatch_t pmatch[restrict], int eflags)
{
	struct re_pattern_buffer local_buf;
	struct re_registers regs = { 0 };
	const char *subj = string;
	regoff_t start_off = 0;
	size_t slen;
	regoff_t pos;

	if (!preg || !preg->buffer || preg->used != RE_GNU_USED_TAG || !string)
		return REG_BADPAT;

	if (eflags & REG_STARTEND) {
		if (!pmatch || pmatch[0].rm_so < 0 || pmatch[0].rm_eo < pmatch[0].rm_so)
			return REG_NOMATCH;
		start_off = pmatch[0].rm_so;
		subj = string + start_off;
		slen = (size_t)(pmatch[0].rm_eo - start_off);
	} else {
		slen = strlen(string);
	}
	if (slen > (size_t)INT_MAX)
		return REG_ESPACE;

	local_buf = *preg;
	local_buf.regs_allocated = REGS_UNALLOCATED;

	pos = gnu_search_internal(&local_buf, subj, (regoff_t)slen, NULL, 0,
	                          0, (regoff_t)slen,
	                          (!local_buf.no_sub && nmatch > 0 && pmatch) ? &regs : NULL,
	                          (regoff_t)slen,
	                          local_buf.not_bol || ((eflags & REG_NOTBOL) != 0),
	                          local_buf.not_eol || ((eflags & REG_NOTEOL) != 0),
	                          NULL);
	if (pos < 0) {
		free(regs.start);
		free(regs.end);
		return (pos == RE_MATCH_ERROR) ? REG_ESPACE : REG_NOMATCH;
	}

	if (!local_buf.no_sub && nmatch > 0 && pmatch) {
		for (size_t i = 0; i < nmatch; i++) {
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
