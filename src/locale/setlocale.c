#define _GNU_SOURCE
#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include "locale_impl.h"
#include "libc.h"
#include "lock.h"

/*
 * 12 leaf locale categories: 6 standard POSIX categories (0..5: LC_CTYPE ..
 * LC_MESSAGES) stored in libc.global_locale.cat[0..5], plus 6 extended
 * categories (7..12: LC_PAPER .. LC_IDENTIFICATION, skipping LC_ALL == 6)
 * stored in ext_cats[0..5] and indexed at slots 6..11 in lc_names[].
 */
#define LC_LEAF_CNT  12
#define LC_EXT_EXTRA (LC_IDENTIFICATION - LC_ALL)

static char buf[LC_LEAF_CNT * (sizeof("LC_IDENTIFICATION=") + LOCALE_NAME_MAX)];
static const struct __locale_map *ext_cats[LC_EXT_EXTRA];

static const char *const lc_names[LC_LEAF_CNT] = {
	[LC_CTYPE]              = "LC_CTYPE",
	[LC_NUMERIC]            = "LC_NUMERIC",
	[LC_TIME]               = "LC_TIME",
	[LC_COLLATE]            = "LC_COLLATE",
	[LC_MONETARY]           = "LC_MONETARY",
	[LC_MESSAGES]           = "LC_MESSAGES",
	[LC_PAPER - 1]          = "LC_PAPER",
	[LC_NAME - 1]           = "LC_NAME",
	[LC_ADDRESS - 1]        = "LC_ADDRESS",
	[LC_TELEPHONE - 1]      = "LC_TELEPHONE",
	[LC_MEASUREMENT - 1]    = "LC_MEASUREMENT",
	[LC_IDENTIFICATION - 1] = "LC_IDENTIFICATION",
};

static int apply_lc_all_keyed(const char *name, struct __locale_struct *tmp_loc,
                              const struct __locale_map *tmp_ext[LC_EXT_EXTRA])
{
	char part[LOCALE_NAME_MAX + 1];
	const char *p = name;

	while (*p) {
		const char *z = __strchrnul(p, ';');
		const char *eq = memchr(p, '=', (size_t)(z - p));
		const struct __locale_map *lm;
		int slot = -1;

		if (!eq || z - (eq + 1) > LOCALE_NAME_MAX)
			return -1;
		for (int i = 0; i < LC_LEAF_CNT; i++) {
			size_t kl = strlen(lc_names[i]);
			if ((size_t)(eq - p) == kl && !memcmp(p, lc_names[i], kl)) {
				slot = i;
				break;
			}
		}
		if (slot < 0)
			return -1;

		memcpy(part, eq + 1, (size_t)(z - (eq + 1)));
		part[z - (eq + 1)] = 0;
		lm = __get_locale(slot < LC_ALL ? slot : LC_CTYPE, part);
		if (lm == LOC_MAP_FAILED)
			return -1;
		if (slot < LC_ALL)
			tmp_loc->cat[slot] = lm;
		else
			tmp_ext[slot - LC_ALL] = lm;
		p = *z ? z + 1 : z;
	}
	return 0;
}

static int apply_lc_all_positional(const char *name, struct __locale_struct *tmp_loc,
                                   const struct __locale_map *tmp_ext[LC_EXT_EXTRA])
{
	char part[LOCALE_NAME_MAX + 1] = "C.UTF-8";
	const char *p = name;
	const struct __locale_map *lm;

	for (int i = 0; i < LC_ALL; i++) {
		const char *z = __strchrnul(p, ';');
		if (z - p <= LOCALE_NAME_MAX) {
			memcpy(part, p, (size_t)(z - p));
			part[z - p] = 0;
			if (*z)
				p = z + 1;
		}
		lm = __get_locale(i, part);
		if (lm == LOC_MAP_FAILED)
			return -1;
		tmp_loc->cat[i] = lm;
	}
	lm = __get_locale(LC_CTYPE, part);
	if (lm == LOC_MAP_FAILED)
		lm = tmp_loc->cat[0];
	for (int i = 0; i < LC_EXT_EXTRA; i++)
		tmp_ext[i] = lm;
	return 0;
}

static char *format_lc_all(void)
{
	char *s = buf;
	const struct __locale_map *base = libc.global_locale.cat[0];
	const char *single = base ? base->name : "C";
	int same = 0;

	for (int i = 0; i < LC_LEAF_CNT; i++) {
		const struct __locale_map *lm = (i < LC_ALL)
			? libc.global_locale.cat[i] : ext_cats[i - LC_ALL];
		const char *val = lm ? lm->name : "C";
		size_t kl = strlen(lc_names[i]);
		size_t vl = strlen(val);

		if (lm == base)
			same++;
		memcpy(s, lc_names[i], kl);
		s[kl] = '=';
		memcpy(s + kl + 1, val, vl);
		s[kl + 1 + vl] = ';';
		s += kl + 1 + vl + 1;
	}
	*--s = 0;
	return (same == LC_LEAF_CNT) ? (char *)single : buf;
}

char *setlocale(int cat, const char *name)
{
	const struct __locale_map *lm;

	if ((unsigned)cat > LC_IDENTIFICATION)
		return 0;

	LOCK(__locale_lock);

	/*
	 * For LC_ALL, return a single locale name when all categories match,
	 * or "LC_CAT=val;..." when heterogeneous; accept both keyed and bare
	 * semicolon-separated composite strings on input.
	 */
	if (cat == LC_ALL) {
		if (name) {
			struct __locale_struct tmp_locale = libc.global_locale;
			const struct __locale_map *tmp_ext[LC_EXT_EXTRA];
			int rc;

			memcpy(tmp_ext, ext_cats, sizeof(tmp_ext));
			rc = strchr(name, '=')
				? apply_lc_all_keyed(name, &tmp_locale, tmp_ext)
				: apply_lc_all_positional(name, &tmp_locale, tmp_ext);
			if (rc < 0) {
				UNLOCK(__locale_lock);
				return 0;
			}
			libc.global_locale = tmp_locale;
			memcpy(ext_cats, tmp_ext, sizeof(ext_cats));
		}
		char *ret = format_lc_all();
		UNLOCK(__locale_lock);
		return ret;
	}

	if (cat > LC_ALL) {
		int idx = cat - (LC_ALL + 1);
		if (name) {
			lm = __get_locale(LC_CTYPE, name);
			if (lm == LOC_MAP_FAILED) {
				UNLOCK(__locale_lock);
				return 0;
			}
			ext_cats[idx] = lm;
		} else {
			lm = ext_cats[idx];
		}
		char *ret = lm ? (char *)lm->name : "C";
		UNLOCK(__locale_lock);
		return ret;
	}

	if (name) {
		lm = __get_locale(cat, name);
		if (lm == LOC_MAP_FAILED) {
			UNLOCK(__locale_lock);
			return 0;
		}
		libc.global_locale.cat[cat] = lm;
	} else {
		lm = libc.global_locale.cat[cat];
	}
	char *ret = lm ? (char *)lm->name : "C";

	UNLOCK(__locale_lock);
	return ret;
}
