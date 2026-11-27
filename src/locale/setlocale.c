#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include "locale_impl.h"
#include "libc.h"
#include "lock.h"

#define LC_EXT_CNT 12

static char buf[LC_EXT_CNT*(sizeof("LC_IDENTIFICATION=")+LOCALE_NAME_MAX)];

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

	if ((unsigned)cat > LC_ALL) return 0;

	LOCK(__locale_lock);

	/* For LC_ALL, setlocale is required to return a string which
	 * encodes the current setting for all categories. Emit
	 * "LC_CAT=val;..." when categories differ, and accept both
	 * keyed and legacy bare semicolon-separated inputs. */
	if (cat == LC_ALL) {
		int i;
		if (name) {
			struct __locale_struct tmp_locale = libc.global_locale;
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
					if (cat_idx < LC_ALL) {
						lm = __get_locale(cat_idx, part);
						if (lm == LOC_MAP_FAILED) {
							UNLOCK(__locale_lock);
							return 0;
						}
						tmp_locale.cat[cat_idx] = lm;
					}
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
			}
			libc.global_locale = tmp_locale;
		}
		char *s = buf;
		const char *single = libc.global_locale.cat[0]
			? libc.global_locale.cat[0]->name : "C";
		int same = 0;
		for (i=0; i<LC_EXT_CNT; i++) {
			const struct __locale_map *lm = i < LC_ALL
				? libc.global_locale.cat[i] : 0;
			const char *part = lm ? lm->name : "C";
			size_t kl = strlen(lc_names[i]);
			size_t vl = strlen(part);
			if (i < LC_ALL && lm == libc.global_locale.cat[0]) same++;
			memcpy(s, lc_names[i], kl);
			s[kl] = '=';
			memcpy(s+kl+1, part, vl);
			s[kl+1+vl] = ';';
			s += kl+1+vl+1;
		}
		*--s = 0;
		UNLOCK(__locale_lock);
		return same==LC_ALL ? (char *)single : buf;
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
