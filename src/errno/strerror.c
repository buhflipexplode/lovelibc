#include <errno.h>
#include <stddef.h>
#include <string.h>
#include "locale_impl.h"

/* mips has one error code outside of the 8-bit range due to a
 * historical typo, so we just remap it. */
#if EDQUOT==1133
#define EDQUOT_ORIG 1133
#undef  EDQUOT
#define EDQUOT 109
#endif

static const struct errmsgstr_t {
#define E(n, s) char str##n[sizeof(s)];
#include "__strerror.h"
#undef E
} errmsgstr = {
#define E(n, s) s,
#include "__strerror.h"
#undef E
};

static const unsigned short errmsgidx[] = {
#define E(n, s) [n] = offsetof(struct errmsgstr_t, str##n),
#include "__strerror.h"
#undef E
};

hidden size_t __fmt_unknown_err(int e, char *buf, size_t len)
{
	static const char prefix[] = "Unknown error ";
	char digits[24];
	size_t d = 0, total, pos = 0;
	unsigned u = e < 0 ? 0U - (unsigned)e : (unsigned)e;

	do {
		digits[d++] = '0' + (u % 10U);
		u /= 10U;
	} while (u);

	total = (sizeof prefix - 1) + (e < 0 ? 1U : 0U) + d;
	if (!len)
		return total;
	for (size_t i = 0; i < sizeof prefix - 1 && pos + 1 < len; i++)
		buf[pos++] = prefix[i];
	if (e < 0 && pos + 1 < len)
		buf[pos++] = '-';
	while (d > 0 && pos + 1 < len)
		buf[pos++] = digits[--d];
	buf[pos] = 0;
	return total;
}

char *__strerror_l(int e, locale_t loc)
{
	const char *s;
#ifdef EDQUOT_ORIG
	if (e==EDQUOT) e=0;
	else if (e==EDQUOT_ORIG) e=EDQUOT;
#endif
	if (e != 0 && (e < 0 || (size_t)e >= sizeof errmsgidx / sizeof *errmsgidx || !errmsgidx[e])) {
		static char unkbuf[48];
		__fmt_unknown_err(e, unkbuf, sizeof unkbuf);
		return unkbuf;
	}
	s = (char *)&errmsgstr + errmsgidx[e];
	return (char *)LCTRANS(s, LC_MESSAGES, loc);
}

char *strerror(int e)
{
	return __strerror_l(e, CURRENT_LOCALE);
}

weak_alias(__strerror_l, strerror_l);

const char *__strerrordesc_np(int e)
{
	if (e < 0) return 0;
	if (e == 0) return "Success";
#ifdef EDQUOT_ORIG
	if (e == EDQUOT) return 0;
	if (e == EDQUOT_ORIG) e = EDQUOT;
#endif
	if ((size_t)e >= sizeof errmsgidx / sizeof *errmsgidx || !errmsgidx[e])
		return 0;
	return (const char *)&errmsgstr + errmsgidx[e];
}

weak_alias(__strerrordesc_np, strerrordesc_np);
