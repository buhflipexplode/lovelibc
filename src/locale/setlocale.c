#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include "locale_impl.h"
#include "libc.h"
#include "lock.h"

#define LC_EXT_CNT 12
#define LC_EXT_EXTRA (LC_EXT_CNT - LC_ALL)

static char buf[LC_EXT_CNT*(sizeof("LC_IDENTIFICATION=")+LOCALE_NAME_MAX)];
static const struct __locale_map *ext_cats[LC_EXT_EXTRA];

static const char *const lc_names[LC_EXT_CNT] = {
	[LC_CTYPE]    = "LC_CTYPE",
	[LC_NUMERIC]  = "LC_NUMERIC",
	[LC_TIME]     = "LC_TIME",
	[LC_COLLATE]  = "LC_COLLATE",
	[LC_MONETARY] = "LC_MONETARY",
	[LC_MESSAGES] = "LC_MESSAGES",
	"LC_PAPER",
	"LC_NAME",
	"LC_ADDRESS",
	"LC_TELEPHONE",
	"LC_MEASUREMENT",
	"LC_IDENTIFICATION",
};

char *setlocale(int cat, const char *name)
{
	const struct __locale_map *lm;

	if ((unsigned)cat > LC_ALL + LC_EXT_EXTRA) return 0;

	LOCK(__locale_lock);

	/* For LC_ALL, setlocale is required to return a string which
	 * encodes the current setting for all categories. Emit
	 * "LC_CAT=val;..." when categories differ, and accept both
	 * keyed and legacy bare semicolon-separated inputs. */
	if (cat == LC_ALL) {
		int i;
		if (name) {
			struct __locale_struct tmp_locale = libc.global_locale;
			const struct __locale_map *tmp_ext[LC_EXT_EXTRA];
			memcpy(tmp_ext, ext_cats, sizeof tmp_ext);
			char part[LOCALE_NAME_MAX+1] = "C.UTF-8";
			if (strchr(name, '=')) {
				const char *p = name;
				while (*p) {
					const char *z = __strchrnul(p, ';');
					const char *eq = memchr(p, '=', z - p);
					int cat_idx = -1;
					if (!eq || z - (eq + 1) > LOCALE_NAME_MAX) {
						UNLOCK(__locale_lock);
						return 0;
					}
					for (i = 0; i < LC_EXT_CNT; i++) {
						size_t kl = strlen(lc_names[i]);
						if ((size_t)(eq - p) == kl && !memcmp(p, lc_names[i], kl)) {
							cat_idx = i;
							break;
						}
					}
					if (cat_idx < 0) {
						UNLOCK(__locale_lock);
						return 0;
					}
					memcpy(part, eq + 1, z - (eq + 1));
					part[z - (eq + 1)] = 0;
					lm = __get_locale(cat_idx < LC_ALL ? cat_idx : LC_CTYPE, part);
					if (lm == LOC_MAP_FAILED) {
						UNLOCK(__locale_lock);
						return 0;
					}
					if (cat_idx < LC_ALL)
						tmp_locale.cat[cat_idx] = lm;
					else
						tmp_ext[cat_idx - LC_ALL] = lm;
					p = *z ? z + 1 : z;
				}
			} else {
				const char *p = name;
				for (i=0; i<LC_ALL; i++) {
					const char *z = __strchrnul(p, ';');
					if (z-p <= LOCALE_NAME_MAX) {
						memcpy(part, p, z-p);
						part[z-p] = 0;
						if (*z) p = z+1;
					}
					lm = __get_locale(i, part);
					if (lm == LOC_MAP_FAILED) {
						UNLOCK(__locale_lock);
						return 0;
					}
					tmp_locale.cat[i] = lm;
				}
				lm = __get_locale(LC_CTYPE, part);
				if (lm == LOC_MAP_FAILED) lm = tmp_locale.cat[0];
				for (i=0; i<LC_EXT_EXTRA; i++)
					tmp_ext[i] = lm;
			}
			libc.global_locale = tmp_locale;
			memcpy(ext_cats, tmp_ext, sizeof ext_cats);
		}
		char *s = buf;
		const char *single = libc.global_locale.cat[0]
			? libc.global_locale.cat[0]->name : "C";
		int same = 0;
		for (i=0; i<LC_EXT_CNT; i++) {
			const struct __locale_map *lm = i < LC_ALL
				? libc.global_locale.cat[i] : ext_cats[i - LC_ALL];
			const char *part = lm ? lm->name : "C";
			size_t kl = strlen(lc_names[i]);
			size_t vl = strlen(part);
			if (lm == libc.global_locale.cat[0]) same++;
			memcpy(s, lc_names[i], kl);
			s[kl] = '=';
			memcpy(s+kl+1, part, vl);
			s[kl+1+vl] = ';';
			s += kl+1+vl+1;
		}
		*--s = 0;
		UNLOCK(__locale_lock);
		return same==LC_EXT_CNT ? (char *)single : buf;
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
