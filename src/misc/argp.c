#define _GNU_SOURCE
#include <argp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sysexits.h>

weak const char *argp_program_version = 0;
weak void (*argp_program_version_hook)(FILE *restrict, struct argp_state *restrict) = 0;
weak const char *argp_program_bug_address = 0;
weak error_t argp_err_exit_status = EX_USAGE;

#define KEY_USAGE (-3)

struct parser_node {
	const struct argp *argp;
	void *input;
	void **child_inputs;
	void *hook;
	unsigned num_args;
	int parent_idx;
	int child_slot;
	int flags;
	const char *header;
	int child_group;
};

struct flat_opt {
	const struct argp_option *opt;
	int parser_idx;
	int key;
	const char *arg;
	int flags;
	int group;
	int builtin;
};

struct argp_pstate {
	struct argp_state state;
	struct parser_node *parsers;
	size_t n_parsers;
	struct flat_opt *opts;
	size_t n_opts;
};

static const char *prog_short_name(int argc, char **argv, const char *fallback)
{
	if (argc > 0 && argv && argv[0]) {
		const char *sl = strrchr(argv[0], '/');
		return (sl && sl[1]) ? sl + 1 : argv[0];
	}
	if (fallback)
		return fallback;
	return program_invocation_short_name ? program_invocation_short_name : "";
}

int _option_is_short(const struct argp_option *opt)
{
	if (!opt || (opt->flags & OPTION_DOC))
		return 0;
	return opt->key > 0 && opt->key <= UCHAR_MAX && isprint((unsigned char)opt->key);
}

int _option_is_end(const struct argp_option *opt)
{
	return !opt || (!opt->key && !opt->name && !opt->doc && !opt->group);
}

void *_argp_input(const struct argp *restrict argp, const struct argp_state *restrict state)
{
	if (!state || !argp)
		return 0;
	if (state->pstate) {
		const struct argp_pstate *ps = state->pstate;
		for (size_t i = 0; i < ps->n_parsers; i++) {
			if (ps->parsers[i].argp == argp)
				return ps->parsers[i].input;
		}
		return 0;
	}
	return (argp == state->root_argp) ? state->input : 0;
}

static size_t count_tree(const struct argp *argp)
{
	if (!argp)
		return 0;
	size_t cnt = 1;
	if (argp->children) {
		for (const struct argp_child *c = argp->children; c->argp; c++)
			cnt += count_tree(c->argp);
	}
	return cnt;
}

static int flatten_tree(const struct argp *argp, struct parser_node *nodes,
                        size_t *idx, int parent_idx, int child_slot,
                        int child_flags, const char *header, int child_group)
{
	if (!argp)
		return 0;
	size_t cur = (*idx)++;
	nodes[cur].argp = argp;
	nodes[cur].input = 0;
	nodes[cur].child_inputs = 0;
	nodes[cur].hook = 0;
	nodes[cur].num_args = 0;
	nodes[cur].parent_idx = parent_idx;
	nodes[cur].child_slot = child_slot;
	nodes[cur].flags = child_flags;
	nodes[cur].header = header;
	nodes[cur].child_group = child_group;

	if (argp->children) {
		size_t n_ch = 0;
		for (const struct argp_child *c = argp->children; c->argp; c++)
			n_ch++;
		if (n_ch > 0) {
			nodes[cur].child_inputs = calloc(n_ch, sizeof(void *));
			if (!nodes[cur].child_inputs)
				return -1;
			int slot = 0;
			for (const struct argp_child *c = argp->children; c->argp; c++, slot++) {
				if (flatten_tree(c->argp, nodes, idx, (int)cur, slot,
				                 c->flags, c->header, c->group) < 0)
					return -1;
			}
		}
	}
	return 0;
}

static error_t call_parser(struct argp_pstate *ps, size_t idx, int key, char *arg)
{
	struct parser_node *n = &ps->parsers[idx];
	if (!n->argp->parser)
		return ARGP_ERR_UNKNOWN;
	ps->state.input = n->input;
	ps->state.hook = n->hook;
	ps->state.child_inputs = n->child_inputs;
	error_t err = n->argp->parser(key, arg, &ps->state);
	n->hook = ps->state.hook;
	ps->state.input = ps->n_parsers ? ps->parsers[0].input : 0;
	return err;
}

static const struct argp_option builtin_opts[] = {
	{ "help", '?', 0, 0, "Give this help list", -1 },
	{ "usage", KEY_USAGE, 0, 0, "Give a short usage message", -1 },
	{ "version", 'V', 0, 0, "Print program version", -1 },
	{ 0 }
};

static int collect_options(struct argp_pstate *ps, int include_builtins)
{
	size_t cap = 16;
	ps->opts = malloc(cap * sizeof(struct flat_opt));
	if (!ps->opts)
		return -1;
	ps->n_opts = 0;

	for (size_t i = 0; i < ps->n_parsers; i++) {
		const struct argp_option *o = ps->parsers[i].argp->options;
		if (!o)
			continue;
		int cur_key = 0;
		const char *cur_arg = 0;
		int cur_opt_flags = 0;
		int cur_group = 0;
		for (; !_option_is_end(o); o++) {
			if (ps->n_opts == cap) {
				cap *= 2;
				struct flat_opt *no = realloc(ps->opts, cap * sizeof(struct flat_opt));
				if (!no)
					return -1;
				ps->opts = no;
			}
			if (o->flags & OPTION_ALIAS) {
				ps->opts[ps->n_opts].opt = o;
				ps->opts[ps->n_opts].parser_idx = (int)i;
				ps->opts[ps->n_opts].key = cur_key;
				ps->opts[ps->n_opts].arg = cur_arg;
				ps->opts[ps->n_opts].flags = o->flags | (cur_opt_flags & OPTION_ARG_OPTIONAL);
				ps->opts[ps->n_opts].group = o->group ? o->group : cur_group;
				ps->opts[ps->n_opts].builtin = 0;
			} else {
				cur_key = o->key;
				cur_arg = o->arg;
				cur_opt_flags = o->flags;
				cur_group = o->group ? o->group : ps->parsers[i].child_group;
				ps->opts[ps->n_opts].opt = o;
				ps->opts[ps->n_opts].parser_idx = (int)i;
				ps->opts[ps->n_opts].key = cur_key;
				ps->opts[ps->n_opts].arg = cur_arg;
				ps->opts[ps->n_opts].flags = o->flags;
				ps->opts[ps->n_opts].group = cur_group;
				ps->opts[ps->n_opts].builtin = 0;
			}
			ps->n_opts++;
		}
	}

	if (include_builtins) {
		size_t n_b = 2 + ((argp_program_version || argp_program_version_hook) ? 1 : 0);
		for (size_t b = 0; b < n_b; b++) {
			if (ps->n_opts == cap) {
				cap *= 2;
				struct flat_opt *no = realloc(ps->opts, cap * sizeof(struct flat_opt));
				if (!no)
					return -1;
				ps->opts = no;
			}
			ps->opts[ps->n_opts].opt = &builtin_opts[b];
			ps->opts[ps->n_opts].parser_idx = -1;
			ps->opts[ps->n_opts].key = builtin_opts[b].key;
			ps->opts[ps->n_opts].arg = 0;
			ps->opts[ps->n_opts].flags = 0;
			ps->opts[ps->n_opts].group = -1;
			ps->opts[ps->n_opts].builtin = 1;
			ps->n_opts++;
		}
	}
	return 0;
}

static char *apply_filter(const struct argp *argp, int key, const char *text,
                          void *input, int *must_free)
{
	*must_free = 0;
	if (!argp || !argp->help_filter)
		return (char *)text;
	char *res = argp->help_filter(key, text, input);
	if (res && res != text)
		*must_free = 1;
	return res;
}

static void print_pre_or_post_doc(const struct argp *argp, FILE *stream,
                                  int key, const char *raw, size_t len, void *input)
{
	if (!raw || len == 0)
		return;
	char *copy = malloc(len + 1);
	if (!copy)
		return;
	memcpy(copy, raw, len);
	copy[len] = '\0';
	int mf = 0;
	char *out = apply_filter(argp, key, copy, input, &mf);
	if (out) {
		if (*out) {
			fputs(out, stream);
			if (out[strlen(out) - 1] != '\n')
				fputc('\n', stream);
		}
		if (mf)
			free(out);
	}
	free(copy);
}

static void help_usage_line(struct argp_pstate *ps, FILE *stream, unsigned flags,
                            const char *name, const struct argp *root)
{
	fprintf(stream, "Usage: %s", name);
	if (flags & ARGP_HELP_SHORT_USAGE) {
		int has_opt = 0;
		for (size_t i = 0; i < ps->n_opts; i++) {
			if (!(ps->opts[i].opt->flags & (OPTION_HIDDEN | OPTION_DOC | OPTION_NO_USAGE))) {
				has_opt = 1;
				break;
			}
		}
		if (has_opt)
			fputs(" [OPTION...]", stream);
	} else {
		/* Short options without args */
		int started = 0;
		for (size_t i = 0; i < ps->n_opts; i++) {
			const struct argp_option *o = ps->opts[i].opt;
			if ((o->flags & (OPTION_HIDDEN | OPTION_DOC | OPTION_NO_USAGE)) || ps->opts[i].arg)
				continue;
			if (_option_is_short(o) && !(o->flags & OPTION_ALIAS)) {
				if (!started) {
					fputs(" [-", stream);
					started = 1;
				}
				fputc(o->key, stream);
			}
		}
		if (started)
			fputc(']', stream);

		/* Short options with args */
		for (size_t i = 0; i < ps->n_opts; i++) {
			const struct argp_option *o = ps->opts[i].opt;
			if ((o->flags & (OPTION_HIDDEN | OPTION_DOC | OPTION_NO_USAGE)) || !ps->opts[i].arg)
				continue;
			if (_option_is_short(o) && !(o->flags & OPTION_ALIAS)) {
				if (ps->opts[i].flags & OPTION_ARG_OPTIONAL)
					fprintf(stream, " [-%c[%s]]", o->key, ps->opts[i].arg);
				else
					fprintf(stream, " [-%c %s]", o->key, ps->opts[i].arg);
			}
		}

		/* Long options */
		const char *prefix = (flags & ARGP_HELP_LONG_ONLY) ? "-" : "--";
		for (size_t i = 0; i < ps->n_opts; i++) {
			const struct argp_option *o = ps->opts[i].opt;
			if ((o->flags & (OPTION_HIDDEN | OPTION_DOC | OPTION_NO_USAGE)) || !o->name)
				continue;
			if (_option_is_short(o))
				continue;
			if (ps->opts[i].arg) {
				if (ps->opts[i].flags & OPTION_ARG_OPTIONAL)
					fprintf(stream, " [%s%s[=%s]]", prefix, o->name, ps->opts[i].arg);
				else
					fprintf(stream, " [%s%s=%s]", prefix, o->name, ps->opts[i].arg);
			} else {
				fprintf(stream, " [%s%s]", prefix, o->name);
			}
		}
	}

	if (root && root->args_doc) {
		int mf = 0;
		void *in = ps->n_parsers ? ps->parsers[0].input : 0;
		char *ad = apply_filter(root, ARGP_KEY_HELP_ARGS_DOC, root->args_doc, in, &mf);
		if (ad) {
			if (*ad)
				fprintf(stream, " %s", ad);
			if (mf)
				free(ad);
		}
	}
	fputc('\n', stream);
}

static int group_cmp(const void *a, const void *b)
{
	int ga = *(const int *)a;
	int gb = *(const int *)b;
	int ca = ga < 0;
	int cb = gb < 0;
	if (ca != cb)
		return ca - cb;
	return (ga > gb) - (ga < gb);
}

static void help_long_options(struct argp_pstate *ps, FILE *stream, unsigned flags,
                              const struct argp *root)
{
	/* Collect distinct groups across all options */
	int groups_buf[64];
	int *groups = groups_buf;
	size_t ng = 0, gcap = 64;

	for (size_t i = 0; i < ps->n_opts; i++) {
		if (ps->opts[i].opt->flags & OPTION_HIDDEN)
			continue;
		int g = ps->opts[i].group;
		int found = 0;
		for (size_t j = 0; j < ng; j++) {
			if (groups[j] == g) {
				found = 1;
				break;
			}
		}
		if (!found) {
			if (ng == gcap) {
				size_t ncap = gcap * 2;
				int *ngp = (groups == groups_buf)
					? malloc(ncap * sizeof(int))
					: realloc(groups, ncap * sizeof(int));
				if (!ngp)
					break;
				if (groups == groups_buf)
					memcpy(ngp, groups_buf, ng * sizeof(int));
				groups = ngp;
				gcap = ncap;
			}
			groups[ng++] = g;
		}
	}

	if (ng > 1)
		qsort(groups, ng, sizeof(int), group_cmp);

	const char *lprefix = (flags & ARGP_HELP_LONG_ONLY) ? "-" : "--";
	int printed_any_section = 0;
	int last_parser = -2;

	for (size_t gi = 0; gi < ng; gi++) {
		int g = groups[gi];
		int group_has_output = 0;
		for (size_t i = 0; i < ps->n_opts; i++) {
			const struct argp_option *o = ps->opts[i].opt;
			if ((o->flags & OPTION_HIDDEN) || ps->opts[i].group != g)
				continue;
			if (o->flags & OPTION_ALIAS)
				continue;

			if (!group_has_output && printed_any_section)
				fputc('\n', stream);
			if (ps->opts[i].parser_idx >= 0 && ps->opts[i].parser_idx != last_parser) {
				last_parser = ps->opts[i].parser_idx;
				const struct parser_node *pn = &ps->parsers[last_parser];
				if (pn->header) {
					if (group_has_output)
						fputc('\n', stream);
					if (pn->header[0]) {
						int mf = 0;
						char *hd = apply_filter(pn->argp, ARGP_KEY_HELP_HEADER,
							pn->header, pn->input, &mf);
						if (hd) {
							fprintf(stream, "%s\n", hd);
							if (mf)
								free(hd);
						}
					} else if (!group_has_output && printed_any_section) {
						/* blank line already emitted */
					} else {
						fputc('\n', stream);
					}
				}
			}
			group_has_output = 1;
			printed_any_section = 1;

			if (o->flags & OPTION_DOC) {
				if (o->name)
					fprintf(stream, "  %s", o->name);
				if (o->doc)
					fprintf(stream, "%s%s", o->name ? "  " : "  ", o->doc);
				fputc('\n', stream);
				continue;
			}

			char left[256];
			size_t pos = 0;
			pos += (size_t)snprintf(left + pos, sizeof left - pos, "  ");
			if (_option_is_short(o)) {
				pos += (size_t)snprintf(left + pos, sizeof left - pos, "-%c", o->key);
				if (o->name)
					pos += (size_t)snprintf(left + pos, sizeof left - pos, ", ");
			} else if (o->name) {
				pos += (size_t)snprintf(left + pos, sizeof left - pos, "    ");
			}

			if (o->name)
				pos += (size_t)snprintf(left + pos, sizeof left - pos, "%s%s", lprefix, o->name);

			/* Append any immediately following OPTION_ALIAS entries */
			size_t j = i + 1;
			while (j < ps->n_opts && (ps->opts[j].opt->flags & OPTION_ALIAS) &&
			       ps->opts[j].parser_idx == ps->opts[i].parser_idx) {
				const struct argp_option *ao = ps->opts[j].opt;
				if (!(ao->flags & OPTION_HIDDEN)) {
					if (ao->name)
						pos += (size_t)snprintf(left + pos, sizeof left - pos, ", %s%s", lprefix, ao->name);
					else if (_option_is_short(ao))
						pos += (size_t)snprintf(left + pos, sizeof left - pos, ", -%c", ao->key);
				}
				j++;
			}

			if (ps->opts[i].arg) {
				if (ps->opts[i].flags & OPTION_ARG_OPTIONAL)
					pos += (size_t)snprintf(left + pos, sizeof left - pos, "[=%s]", ps->opts[i].arg);
				else
					pos += (size_t)snprintf(left + pos, sizeof left - pos, "=%s", ps->opts[i].arg);
			}

			if (o->doc) {
				if (pos < 28)
					fprintf(stream, "%-29s%s\n", left, o->doc);
				else
					fprintf(stream, "%s\n%29s%s\n", left, "", o->doc);
			} else {
				fprintf(stream, "%s\n", left);
			}
		}
	}

	if (root && root->help_filter) {
		int mf = 0;
		void *in = ps->n_parsers ? ps->parsers[0].input : 0;
		char *ex = apply_filter(root, ARGP_KEY_HELP_EXTRA, "", in, &mf);
		if (ex) {
			if (*ex) {
				fputs(ex, stream);
				if (ex[strlen(ex) - 1] != '\n')
					fputc('\n', stream);
			}
			if (mf)
				free(ex);
		}
	}

	if (groups != groups_buf)
		free(groups);
}

static void argp_help_internal(const struct argp *argp, FILE *stream,
                               unsigned flags, const char *name,
                               const struct argp_state *state)
{
	if (!stream)
		return;
	if (!name)
		name = program_invocation_short_name ? program_invocation_short_name : "";

	struct argp_pstate ps;
	memset(&ps, 0, sizeof ps);

	size_t n = count_tree(argp);
	if (n > 0) {
		ps.parsers = calloc(n, sizeof(struct parser_node));
		if (!ps.parsers)
			return;
		size_t idx = 0;
		if (flatten_tree(argp, ps.parsers, &idx, -1, 0, 0, 0, 0) < 0) {
			for (size_t i = 0; i < n; i++)
				free(ps.parsers[i].child_inputs);
			free(ps.parsers);
			return;
		}
		ps.n_parsers = idx;
		if (state && state->pstate) {
			const struct argp_pstate *parent_ps = state->pstate;
			for (size_t i = 0; i < ps.n_parsers && i < parent_ps->n_parsers; i++)
				ps.parsers[i].input = parent_ps->parsers[i].input;
		} else if (state) {
			ps.parsers[0].input = state->input;
		}
	}

	int include_builtins = !(state && (state->flags & ARGP_NO_HELP));
	if (collect_options(&ps, include_builtins) < 0) {
		for (size_t i = 0; i < ps.n_parsers; i++)
			free(ps.parsers[i].child_inputs);
		free(ps.parsers);
		free(ps.opts);
		return;
	}

	if (flags & (ARGP_HELP_USAGE | ARGP_HELP_SHORT_USAGE))
		help_usage_line(&ps, stream, flags, name, argp);

	if (flags & ARGP_HELP_PRE_DOC) {
		for (size_t i = 0; i < ps.n_parsers; i++) {
			const char *d = ps.parsers[i].argp->doc;
			if (!d)
				continue;
			const char *vt = strchr(d, '\v');
			size_t len = vt ? (size_t)(vt - d) : strlen(d);
			print_pre_or_post_doc(ps.parsers[i].argp, stream,
				ARGP_KEY_HELP_PRE_DOC, d, len, ps.parsers[i].input);
		}
	}

	if (flags & ARGP_HELP_LONG) {
		fputc('\n', stream);
		help_long_options(&ps, stream, flags, argp);
	}

	if (flags & ARGP_HELP_POST_DOC) {
		for (size_t i = 0; i < ps.n_parsers; i++) {
			const char *d = ps.parsers[i].argp->doc;
			if (!d)
				continue;
			const char *vt = strchr(d, '\v');
			if (vt && vt[1])
				print_pre_or_post_doc(ps.parsers[i].argp, stream,
					ARGP_KEY_HELP_POST_DOC, vt + 1, strlen(vt + 1),
					ps.parsers[i].input);
		}
	}

	if (flags & ARGP_HELP_SEE)
		fprintf(stream, "Try `%s --help' or `%s --usage' for more information.\n",
			name, name);

	if ((flags & ARGP_HELP_BUG_ADDR) && argp_program_bug_address)
		fprintf(stream, "Report bugs to %s.\n", argp_program_bug_address);

	free(ps.opts);
	for (size_t i = 0; i < ps.n_parsers; i++)
		free(ps.parsers[i].child_inputs);
	free(ps.parsers);
}

void argp_help(const struct argp *restrict argp, FILE *restrict stream,
               unsigned flags, char *restrict name)
{
	argp_help_internal(argp, stream, flags, name, 0);
}

void argp_state_help(const struct argp_state *restrict state, FILE *restrict stream,
                     unsigned int flags)
{
	if (!stream || (state && (state->flags & ARGP_NO_ERRS)))
		return;
	if (state && (state->flags & ARGP_LONG_ONLY))
		flags |= ARGP_HELP_LONG_ONLY;
	argp_help_internal(state ? state->root_argp : 0, stream, flags,
		state ? state->name : 0, state);
	if (!state || !(state->flags & ARGP_NO_EXIT)) {
		if (flags & ARGP_HELP_EXIT_ERR)
			exit(argp_err_exit_status);
		if (flags & ARGP_HELP_EXIT_OK)
			exit(0);
	}
}

void argp_usage(const struct argp_state *state)
{
	argp_state_help(state, state ? state->err_stream : stderr, ARGP_HELP_STD_USAGE);
}

void argp_error(const struct argp_state *restrict state, const char *restrict fmt, ...)
{
	if (state && (state->flags & ARGP_NO_ERRS))
		return;
	FILE *stream = state ? state->err_stream : stderr;
	if (!stream)
		return;
	const char *name = (state && state->name) ? state->name
		: (program_invocation_short_name ? program_invocation_short_name : "");
	fprintf(stream, "%s: ", name);
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stream, fmt, ap);
	va_end(ap);
	fputc('\n', stream);
	argp_state_help(state, stream, ARGP_HELP_STD_ERR);
}

void argp_failure(const struct argp_state *restrict state, int status, int errnum,
                  const char *restrict fmt, ...)
{
	if (!(state && (state->flags & ARGP_NO_ERRS))) {
		FILE *stream = state ? state->err_stream : stderr;
		if (stream) {
			const char *name = (state && state->name) ? state->name
				: (program_invocation_short_name ? program_invocation_short_name : "");
			fputs(name, stream);
			if (fmt) {
				fputs(": ", stream);
				va_list ap;
				va_start(ap, fmt);
				vfprintf(stream, fmt, ap);
				va_end(ap);
			}
			if (errnum)
				fprintf(stream, ": %s", strerror(errnum));
			fputc('\n', stream);
		}
	}
	if (status != 0 && (!state || !(state->flags & ARGP_NO_EXIT)))
		exit(status);
}

static void rotate_argv(char **argv, int first, int mid, int count)
{
	for (int k = 0; k < count; k++) {
		char *tmp = argv[mid + k];
		for (int j = mid + k; j > first + k; j--)
			argv[j] = argv[j - 1];
		argv[first + k] = tmp;
	}
}

static const struct flat_opt *find_short_opt(const struct argp_pstate *ps, int c)
{
	for (size_t i = 0; i < ps->n_opts; i++) {
		const struct argp_option *o = ps->opts[i].opt;
		if (o->flags & OPTION_DOC)
			continue;
		if (o->key == c)
			return &ps->opts[i];
	}
	return 0;
}

static const struct flat_opt *find_long_opt(const struct argp_pstate *ps,
                                            const char *name, size_t namelen,
                                            int *ambig)
{
	const struct flat_opt *match = 0;
	*ambig = 0;
	for (size_t i = 0; i < ps->n_opts; i++) {
		const struct argp_option *o = ps->opts[i].opt;
		if ((o->flags & OPTION_DOC) || !o->name)
			continue;
		size_t olen = strlen(o->name);
		if (olen == namelen && memcmp(o->name, name, namelen) == 0)
			return &ps->opts[i];
		if (olen > namelen && memcmp(o->name, name, namelen) == 0) {
			if (!match) {
				match = &ps->opts[i];
			} else if (match->parser_idx != ps->opts[i].parser_idx ||
			           match->key != ps->opts[i].key) {
				*ambig = 1;
			}
		}
	}
	if (*ambig)
		return 0;
	return match;
}

static error_t handle_matched_opt(struct argp_pstate *ps, const struct flat_opt *fo,
                                  char *optarg, int *stopped)
{
	if (fo->builtin) {
		if (fo->key == '?') {
			argp_state_help(&ps->state, ps->state.out_stream, ARGP_HELP_STD_HELP);
			*stopped = 1;
			return 0;
		}
		if (fo->key == KEY_USAGE) {
			argp_state_help(&ps->state, ps->state.out_stream,
				ARGP_HELP_USAGE | ARGP_HELP_EXIT_OK);
			*stopped = 1;
			return 0;
		}
		if (fo->key == 'V') {
			if (ps->state.out_stream) {
				if (argp_program_version_hook)
					argp_program_version_hook(ps->state.out_stream, &ps->state);
				else if (argp_program_version)
					fprintf(ps->state.out_stream, "%s\n", argp_program_version);
			}
			if (!(ps->state.flags & ARGP_NO_EXIT))
				exit(0);
			*stopped = 1;
			return 0;
		}
	}
	error_t e = call_parser(ps, (size_t)fo->parser_idx, fo->key, optarg);
	if (e == ARGP_ERR_UNKNOWN) {
		argp_error(&ps->state, "unrecognized option");
		return EINVAL;
	}
	return e;
}

static error_t parse_long_elem(struct argp_pstate *ps, int idx, int argc, char **argv,
                               const char *prefix, int *consumed, int *stopped,
                               int allow_unknown_return)
{
	const char *s = argv[idx] + strlen(prefix);
	const char *eq = strchr(s, '=');
	size_t nlen = eq ? (size_t)(eq - s) : strlen(s);
	int ambig = 0;
	const struct flat_opt *fo = find_long_opt(ps, s, nlen, &ambig);
	if (!fo) {
		if (allow_unknown_return)
			return ARGP_ERR_UNKNOWN;
		if (ambig)
			argp_error(&ps->state, "option '%s' is ambiguous", argv[idx]);
		else
			argp_error(&ps->state, "unrecognized option '%s'", argv[idx]);
		return EINVAL;
	}

	char *optarg = 0;
	*consumed = 1;
	if (eq) {
		if (!fo->arg) {
			argp_error(&ps->state, "option '%s%.*s' doesn't allow an argument",
				prefix, (int)nlen, s);
			return EINVAL;
		}
		optarg = (char *)(eq + 1);
	} else if (fo->arg && !(fo->flags & OPTION_ARG_OPTIONAL)) {
		if (idx + 1 >= argc) {
			argp_error(&ps->state, "option '%s%.*s' requires an argument",
				prefix, (int)nlen, s);
			return EINVAL;
		}
		optarg = argv[idx + 1];
		*consumed = 2;
	}
	return handle_matched_opt(ps, fo, optarg, stopped);
}

static error_t parse_short_cluster(struct argp_pstate *ps, int idx, int argc, char **argv,
                                   int *consumed, int *stopped)
{
	char *p = argv[idx] + 1;
	*consumed = 1;
	while (*p) {
		unsigned char c = (unsigned char)*p;
		const struct flat_opt *fo = find_short_opt(ps, c);
		if (!fo) {
			argp_error(&ps->state, "invalid option -- '%c'", c);
			return EINVAL;
		}
		char *optarg = 0;
		if (fo->arg && !(fo->flags & OPTION_ARG_OPTIONAL)) {
			if (p[1]) {
				optarg = p + 1;
				p += strlen(p);
			} else if (idx + 1 < argc) {
				optarg = argv[idx + 1];
				*consumed = 2;
				p++;
			} else {
				argp_error(&ps->state, "option requires an argument -- '%c'", c);
				return EINVAL;
			}
		} else if (fo->arg && (fo->flags & OPTION_ARG_OPTIONAL)) {
			if (p[1]) {
				optarg = p + 1;
				p += strlen(p);
			} else {
				p++;
			}
		} else {
			p++;
		}
		error_t e = handle_matched_opt(ps, fo, optarg, stopped);
		if (e || *stopped)
			return e;
	}
	return 0;
}

static error_t dispatch_positional(struct argp_pstate *ps, int *stopped_args)
{
	int cur_idx = ps->state.next;
	char *arg = ps->state.argv[cur_idx];
	ps->state.next++;

	for (size_t i = 0; i < ps->n_parsers; i++) {
		error_t e = call_parser(ps, i, ARGP_KEY_ARG, arg);
		if (e == 0) {
			ps->parsers[i].num_args++;
			if (ps->state.next > cur_idx)
				ps->state.arg_num++;
			return 0;
		}
		if (e != ARGP_ERR_UNKNOWN)
			return e;
	}

	ps->state.next = cur_idx;
	for (size_t i = 0; i < ps->n_parsers; i++) {
		int saved_next = ps->state.next;
		error_t e = call_parser(ps, i, ARGP_KEY_ARGS, 0);
		if (e == 0) {
			ps->parsers[i].num_args++;
			if (ps->state.next == saved_next)
				ps->state.next = ps->state.argc;
			return 0;
		}
		if (e != ARGP_ERR_UNKNOWN)
			return e;
	}

	*stopped_args = 1;
	return 0;
}

error_t argp_parse(const struct argp *restrict argp, int argc, char **restrict argv,
                   unsigned flags, int *restrict arg_index, void *restrict input)
{
	struct argp_pstate ps;
	memset(&ps, 0, sizeof ps);

	ps.state.root_argp = argp;
	ps.state.argc = argc;
	ps.state.argv = argv;
	ps.state.flags = flags;
	ps.state.name = (char *)prog_short_name(argc, argv, 0);
	ps.state.err_stream = stderr;
	ps.state.out_stream = stdout;
	ps.state.input = input;
	ps.state.pstate = &ps;

	size_t n = count_tree(argp);
	if (n > 0) {
		ps.parsers = calloc(n, sizeof(struct parser_node));
		if (!ps.parsers)
			return ENOMEM;
		size_t idx = 0;
		if (flatten_tree(argp, ps.parsers, &idx, -1, 0, 0, 0, 0) < 0) {
			for (size_t i = 0; i < n; i++)
				free(ps.parsers[i].child_inputs);
			free(ps.parsers);
			return ENOMEM;
		}
		ps.n_parsers = idx;
	}

	if (collect_options(&ps, !(flags & ARGP_NO_HELP)) < 0) {
		for (size_t i = 0; i < ps.n_parsers; i++)
			free(ps.parsers[i].child_inputs);
		free(ps.parsers);
		free(ps.opts);
		return ENOMEM;
	}

	error_t err = 0;

	/* ARGP_KEY_INIT in pre-order */
	for (size_t i = 0; i < ps.n_parsers; i++) {
		if (i == 0) {
			ps.parsers[0].input = input;
		} else {
			int pidx = ps.parsers[i].parent_idx;
			int slot = ps.parsers[i].child_slot;
			if (!ps.parsers[pidx].argp->parser && slot == 0)
				ps.parsers[i].input = ps.parsers[pidx].input;
			else if (ps.parsers[pidx].child_inputs)
				ps.parsers[i].input = ps.parsers[pidx].child_inputs[slot];
		}
		error_t e = call_parser(&ps, i, ARGP_KEY_INIT, 0);
		if (e && e != ARGP_ERR_UNKNOWN) {
			err = e;
			goto finish;
		}
	}

	int start = (flags & ARGP_PARSE_ARGV0) ? 0 : 1;
	if (start > argc)
		start = argc;
	ps.state.next = start;

	int stopped = 0;

	if (flags & ARGP_IN_ORDER) {
		while (ps.state.next < argc && !stopped) {
			int i = ps.state.next;
			char *cur = argv[i];
			if (ps.state.quoted == 0 && strcmp(cur, "--") == 0) {
				ps.state.next++;
				if (ps.state.next < argc)
					ps.state.quoted = ps.state.next;
				continue;
			}
			if (ps.state.quoted == 0 && cur[0] == '-' && cur[1] != '\0') {
				int consumed = 1;
				if (cur[1] == '-') {
					err = parse_long_elem(&ps, i, argc, argv, "--",
						&consumed, &stopped, 0);
				} else if (flags & ARGP_LONG_ONLY) {
					err = parse_long_elem(&ps, i, argc, argv, "-",
						&consumed, &stopped, 1);
					if (err == ARGP_ERR_UNKNOWN)
						err = parse_short_cluster(&ps, i, argc, argv,
							&consumed, &stopped);
				} else {
					err = parse_short_cluster(&ps, i, argc, argv,
						&consumed, &stopped);
				}
				if (err)
					goto finish;
				if (stopped)
					break;
				ps.state.next += consumed;
				continue;
			}
			if (flags & ARGP_NO_ARGS)
				break;
			int stopped_args = 0;
			err = dispatch_positional(&ps, &stopped_args);
			if (err)
				goto finish;
			if (stopped_args)
				break;
		}
	} else {
		int first_nonopt = start;
		int i = start;
		while (i < argc && !stopped) {
			char *cur = argv[i];
			if (strcmp(cur, "--") == 0) {
				rotate_argv(argv, first_nonopt, i, 1);
				first_nonopt++;
				if (first_nonopt < argc)
					ps.state.quoted = first_nonopt;
				break;
			}
			if (cur[0] != '-' || cur[1] == '\0') {
				i++;
				continue;
			}
			int consumed = 1;
			if (cur[1] == '-') {
				err = parse_long_elem(&ps, i, argc, argv, "--",
					&consumed, &stopped, 0);
			} else if (flags & ARGP_LONG_ONLY) {
				err = parse_long_elem(&ps, i, argc, argv, "-",
					&consumed, &stopped, 1);
				if (err == ARGP_ERR_UNKNOWN)
					err = parse_short_cluster(&ps, i, argc, argv,
						&consumed, &stopped);
			} else {
				err = parse_short_cluster(&ps, i, argc, argv,
					&consumed, &stopped);
			}
			if (err)
				goto finish;
			rotate_argv(argv, first_nonopt, i, consumed);
			first_nonopt += consumed;
			i += consumed;
		}
		ps.state.next = stopped ? argc : first_nonopt;

		if (!stopped && !(flags & ARGP_NO_ARGS)) {
			while (ps.state.next < argc) {
				int stopped_args = 0;
				err = dispatch_positional(&ps, &stopped_args);
				if (err)
					goto finish;
				if (stopped_args)
					break;
			}
		}
	}

	if (ps.state.next == argc) {
		for (size_t i = 0; i < ps.n_parsers; i++) {
			if (ps.parsers[i].num_args == 0) {
				error_t e = call_parser(&ps, i, ARGP_KEY_NO_ARGS, 0);
				if (e && e != ARGP_ERR_UNKNOWN) {
					err = e;
					goto finish;
				}
			}
		}
		for (size_t i = ps.n_parsers; i > 0; i--) {
			error_t e = call_parser(&ps, i - 1, ARGP_KEY_END, 0);
			if (e && e != ARGP_ERR_UNKNOWN) {
				err = e;
				goto finish;
			}
		}
	} else {
		if (arg_index) {
			*arg_index = ps.state.next;
		} else {
			argp_error(&ps.state, "Too many arguments");
			err = EINVAL;
		}
	}

finish:
	if (err == 0) {
		for (size_t i = ps.n_parsers; i > 0; i--) {
			error_t e = call_parser(&ps, i - 1, ARGP_KEY_SUCCESS, 0);
			if (e && e != ARGP_ERR_UNKNOWN) {
				err = e;
				break;
			}
		}
	}
	if (err != 0) {
		for (size_t i = 0; i < ps.n_parsers; i++)
			call_parser(&ps, i, ARGP_KEY_ERROR, 0);
	}
	for (size_t i = ps.n_parsers; i > 0; i--)
		call_parser(&ps, i - 1, ARGP_KEY_FINI, 0);

	free(ps.opts);
	for (size_t i = 0; i < ps.n_parsers; i++)
		free(ps.parsers[i].child_inputs);
	free(ps.parsers);
	return err;
}

weak_alias(argp_parse, __argp_parse);
weak_alias(argp_help, __argp_help);
weak_alias(argp_state_help, __argp_state_help);
weak_alias(argp_usage, __argp_usage);
weak_alias(argp_error, __argp_error);
weak_alias(argp_failure, __argp_failure);
weak_alias(_option_is_short, __option_is_short);
weak_alias(_option_is_end, __option_is_end);
weak_alias(_argp_input, __argp_input);
