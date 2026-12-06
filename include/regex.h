#ifndef _REGEX_H
#define _REGEX_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define __NEED_regoff_t
#define __NEED_size_t

#include <bits/alltypes.h>

#ifdef _GNU_SOURCE
#define __REPB_F(x) x
typedef unsigned long int reg_syntax_t;
typedef unsigned int __re_size_t;
typedef unsigned long int __re_long_size_t;
typedef long int s_reg_t;
typedef unsigned long int active_reg_t;
typedef unsigned char *RE_TRANSLATE_TYPE;
#else
#define __REPB_F(x) __##x
typedef unsigned long int __reg_syntax_t;
typedef unsigned long int __re_long_size_t;
#endif

struct re_dfa_t;

typedef struct re_pattern_buffer {
	struct re_dfa_t *__REPB_F(buffer);
	__re_long_size_t __REPB_F(allocated);
	__re_long_size_t __REPB_F(used);
#ifdef _GNU_SOURCE
	reg_syntax_t syntax;
#else
	__reg_syntax_t __syntax;
#endif
	char *__REPB_F(fastmap);
	unsigned char *__REPB_F(translate);
	size_t re_nsub;
	unsigned __REPB_F(can_be_null) : 1;
	unsigned __REPB_F(regs_allocated) : 2;
	unsigned __REPB_F(fastmap_accurate) : 1;
	unsigned __REPB_F(no_sub) : 1;
	unsigned __REPB_F(not_bol) : 1;
	unsigned __REPB_F(not_eol) : 1;
	unsigned __REPB_F(newline_anchor) : 1;
} regex_t;

typedef struct {
	regoff_t rm_so;
	regoff_t rm_eo;
} regmatch_t;

#ifdef _GNU_SOURCE
struct re_registers {
	__re_size_t num_regs;
	regoff_t *start;
	regoff_t *end;
};

#define REGS_UNALLOCATED 0
#define REGS_REALLOCATE  1
#define REGS_FIXED       2

#define RE_NREGS   30
#ifndef RE_DUP_MAX
#define RE_DUP_MAX 0x7fff
#endif

#define RE_BACKSLASH_ESCAPE_IN_LISTS  (1UL << 0)
#define RE_BK_PLUS_QM                 (1UL << 1)
#define RE_CHAR_CLASSES               (1UL << 2)
#define RE_CONTEXT_INDEP_ANCHORS      (1UL << 3)
#define RE_CONTEXT_INDEP_OPS          (1UL << 4)
#define RE_CONTEXT_INVALID_OPS        (1UL << 5)
#define RE_DOT_NEWLINE                (1UL << 6)
#define RE_DOT_NOT_NULL               (1UL << 7)
#define RE_HAT_LISTS_NOT_NEWLINE      (1UL << 8)
#define RE_INTERVALS                  (1UL << 9)
#define RE_LIMITED_OPS                (1UL << 10)
#define RE_NEWLINE_ALT                (1UL << 11)
#define RE_NO_BK_BRACES               (1UL << 12)
#define RE_NO_BK_PARENS               (1UL << 13)
#define RE_NO_BK_REFS                 (1UL << 14)
#define RE_NO_BK_VBAR                 (1UL << 15)
#define RE_NO_EMPTY_RANGES            (1UL << 16)
#define RE_UNMATCHED_RIGHT_PAREN_ORD  (1UL << 17)
#define RE_NO_POSIX_BACKTRACKING      (1UL << 18)
#define RE_NO_GNU_OPS                 (1UL << 19)
#define RE_DEBUG                      (1UL << 20)
#define RE_INVALID_INTERVAL_ORD       (1UL << 21)
#define RE_ICASE                      (1UL << 22)
#define RE_CARET_ANCHORS_HERE         (1UL << 23)
#define RE_CONTEXT_INVALID_DUP        (1UL << 24)
#define RE_NO_SUB                     (1UL << 25)

#define RE_SYNTAX_EMACS 0UL
#define _RE_SYNTAX_POSIX_COMMON \
	(RE_CHAR_CLASSES | RE_DOT_NEWLINE | RE_DOT_NOT_NULL \
	 | RE_INTERVALS | RE_NO_EMPTY_RANGES)
#define RE_SYNTAX_POSIX_BASIC \
	(_RE_SYNTAX_POSIX_COMMON | RE_BK_PLUS_QM | RE_CONTEXT_INVALID_DUP)
#define RE_SYNTAX_POSIX_MINIMAL_BASIC \
	(_RE_SYNTAX_POSIX_COMMON | RE_LIMITED_OPS)
#define RE_SYNTAX_POSIX_EXTENDED \
	(_RE_SYNTAX_POSIX_COMMON | RE_CONTEXT_INDEP_ANCHORS \
	 | RE_CONTEXT_INDEP_OPS | RE_NO_BK_BRACES | RE_NO_BK_PARENS \
	 | RE_NO_BK_VBAR | RE_CONTEXT_INVALID_OPS \
	 | RE_UNMATCHED_RIGHT_PAREN_ORD)
#define RE_SYNTAX_POSIX_MINIMAL_EXTENDED \
	(_RE_SYNTAX_POSIX_COMMON | RE_CONTEXT_INDEP_ANCHORS \
	 | RE_CONTEXT_INVALID_OPS | RE_NO_BK_BRACES | RE_NO_BK_PARENS \
	 | RE_NO_BK_REFS | RE_NO_BK_VBAR | RE_UNMATCHED_RIGHT_PAREN_ORD)
#define RE_SYNTAX_AWK \
	(RE_BACKSLASH_ESCAPE_IN_LISTS | RE_DOT_NOT_NULL \
	 | RE_NO_BK_PARENS | RE_NO_BK_REFS | RE_NO_BK_VBAR \
	 | RE_NO_EMPTY_RANGES | RE_DOT_NEWLINE | RE_CONTEXT_INDEP_ANCHORS \
	 | RE_CHAR_CLASSES | RE_UNMATCHED_RIGHT_PAREN_ORD | RE_NO_GNU_OPS)
#define RE_SYNTAX_GNU_AWK \
	((RE_SYNTAX_POSIX_EXTENDED | RE_BACKSLASH_ESCAPE_IN_LISTS \
	 | RE_INVALID_INTERVAL_ORD) \
	 & ~(RE_DOT_NOT_NULL | RE_CONTEXT_INDEP_OPS | RE_CONTEXT_INVALID_OPS))
#define RE_SYNTAX_POSIX_AWK \
	(RE_SYNTAX_POSIX_EXTENDED | RE_BACKSLASH_ESCAPE_IN_LISTS \
	 | RE_INTERVALS | RE_NO_GNU_OPS | RE_INVALID_INTERVAL_ORD)
#define RE_SYNTAX_GREP \
	((RE_SYNTAX_POSIX_BASIC | RE_NEWLINE_ALT) \
	 & ~(RE_CONTEXT_INVALID_DUP | RE_DOT_NOT_NULL))
#define RE_SYNTAX_EGREP \
	((RE_SYNTAX_POSIX_EXTENDED | RE_INVALID_INTERVAL_ORD | RE_NEWLINE_ALT) \
	 & ~(RE_CONTEXT_INVALID_OPS | RE_DOT_NOT_NULL))
#define RE_SYNTAX_POSIX_EGREP RE_SYNTAX_EGREP
#define RE_SYNTAX_ED          RE_SYNTAX_POSIX_BASIC
#define RE_SYNTAX_SED         RE_SYNTAX_POSIX_BASIC
#endif

#define REG_EXTENDED    1
#define REG_ICASE       2
#define REG_NEWLINE     4
#define REG_NOSUB       8

#define REG_NOTBOL      1
#define REG_NOTEOL      2
#define REG_STARTEND    4

#define REG_OK          0
#define REG_NOMATCH     1
#define REG_BADPAT      2
#define REG_ECOLLATE    3
#define REG_ECTYPE      4
#define REG_EESCAPE     5
#define REG_ESUBREG     6
#define REG_EBRACK      7
#define REG_EPAREN      8
#define REG_EBRACE      9
#define REG_BADBR       10
#define REG_ERANGE      11
#define REG_ESPACE      12
#define REG_BADRPT      13
#define REG_EEND        14
#define REG_ESIZE       15
#define REG_ERPAREN     16

#define REG_ENOSYS      -1

#if (defined(__GNUC__) || defined(__clang__)) && !defined(__LOVELIBC_NO_REGEX_REDIRECT)
int regcomp(regex_t *__restrict, const char *__restrict, int) __asm__("__lovelibc_regcomp");
int regexec(const regex_t *__restrict, const char *__restrict, size_t, regmatch_t *__restrict, int) __asm__("__lovelibc_regexec");
void regfree(regex_t *) __asm__("__lovelibc_regfree");
#else
int regcomp(regex_t *__restrict, const char *__restrict, int);
int regexec(const regex_t *__restrict, const char *__restrict, size_t, regmatch_t *__restrict, int);
void regfree(regex_t *);
#endif

size_t regerror(int, const regex_t *__restrict, char *__restrict, size_t);

#ifdef _GNU_SOURCE
extern reg_syntax_t re_syntax_options;

reg_syntax_t re_set_syntax(reg_syntax_t);
const char *re_compile_pattern(const char *, size_t, struct re_pattern_buffer *);
int re_compile_fastmap(struct re_pattern_buffer *);
regoff_t re_search(struct re_pattern_buffer *, const char *, regoff_t, regoff_t, regoff_t, struct re_registers *);
regoff_t re_search_2(struct re_pattern_buffer *, const char *, regoff_t, const char *, regoff_t, regoff_t, regoff_t, struct re_registers *, regoff_t);
regoff_t re_match(struct re_pattern_buffer *, const char *, regoff_t, regoff_t, struct re_registers *);
regoff_t re_match_2(struct re_pattern_buffer *, const char *, regoff_t, const char *, regoff_t, regoff_t, struct re_registers *, regoff_t);
void re_set_registers(struct re_pattern_buffer *, struct re_registers *, __re_size_t, regoff_t *, regoff_t *);
#endif

#ifdef __cplusplus
}
#endif

#endif
