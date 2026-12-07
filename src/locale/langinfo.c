#define _GNU_SOURCE
#include <locale.h>
#include <langinfo.h>
#include <stdint.h>
#include "locale_impl.h"

#define NL_ITEM_INDEX_MASK  0xffff
#define NL_LOCALE_NAME_IDX  0xffff

/* ISO 216 A4 dimensions in mm, returned via union-word cast in LC_PAPER. */
#define ISO_A4_HEIGHT_MM    297
#define ISO_A4_WIDTH_MM     210

static const char c_time[] =
	"Sun\0" "Mon\0" "Tue\0" "Wed\0" "Thu\0" "Fri\0" "Sat\0"
	"Sunday\0" "Monday\0" "Tuesday\0" "Wednesday\0"
	"Thursday\0" "Friday\0" "Saturday\0"
	"Jan\0" "Feb\0" "Mar\0" "Apr\0" "May\0" "Jun\0"
	"Jul\0" "Aug\0" "Sep\0" "Oct\0" "Nov\0" "Dec\0"
	"January\0"   "February\0" "March\0"    "April\0"
	"May\0"       "June\0"     "July\0"     "August\0"
	"September\0" "October\0"  "November\0" "December\0"
	"AM\0" "PM\0"
	"%a %b %e %T %Y\0"
	"%m/%d/%y\0"
	"%H:%M:%S\0"
	"%I:%M:%S %p\0"
	"\0"
	"\0"
	"%m/%d/%y\0"
	"0123456789\0"
	"%a %b %e %T %Y\0"
	"%H:%M:%S";

static const char c_messages[] = "^[yY]\0" "^[nN]\0" "yes\0" "no";
static const char c_numeric[] = ".\0" "";

static char *codeset_for(locale_t loc)
{
	return loc->cat[LC_CTYPE] ? "UTF-8" : "ASCII";
}

char *__nl_langinfo_l(nl_item item, locale_t loc)
{
	int cat = item >> 16;
	int idx = item & NL_ITEM_INDEX_MASK;
	const char *str;

	if (item == CODESET)
		return codeset_for(loc);

	if (idx == NL_LOCALE_NAME_IDX) {
		if (cat < LC_ALL)
			return loc->cat[cat] ? (char *)loc->cat[cat]->name : "C";
		if (cat >= LC_PAPER && cat <= LC_IDENTIFICATION)
			return "C";
	}

	switch (cat) {
	case LC_NUMERIC:
		if (idx > 1) return "";
		str = c_numeric;
		break;
	case LC_TIME:
		if (idx > 0x31) return "";
		str = c_time;
		break;
	case LC_MONETARY:
		if (idx > 0) return "";
		str = "";
		break;
	case LC_MESSAGES:
		if (idx > 3) return "";
		str = c_messages;
		break;
	case LC_PAPER:
		/* _NL_PAPER_HEIGHT / _NL_PAPER_WIDTH encode integer mm directly as uintptr_t. */
		if (item == _NL_PAPER_HEIGHT)  return (char *)(uintptr_t)ISO_A4_HEIGHT_MM;
		if (item == _NL_PAPER_WIDTH)   return (char *)(uintptr_t)ISO_A4_WIDTH_MM;
		if (item == _NL_PAPER_CODESET) return codeset_for(loc);
		return "";
	case LC_NAME:
		if (item == _NL_NAME_NAME_FMT) return "%p%t%g%t%m%t%f";
		if (item == _NL_NAME_CODESET)  return codeset_for(loc);
		return "";
	case LC_ADDRESS:
		if (item == _NL_ADDRESS_POSTAL_FMT) return "%a%N%f%N%d%N%b%N%s %h %e %r%N%C-%z %T%N%c%N";
		if (item == _NL_ADDRESS_CODESET)    return codeset_for(loc);
		return "";
	case LC_TELEPHONE:
		if (item == _NL_TELEPHONE_TEL_INT_FMT) return "+%c %a %l";
		if (item == _NL_TELEPHONE_CODESET)     return codeset_for(loc);
		return "";
	case LC_MEASUREMENT:
		/* "\1" indicates ISO metric system (1 = metric, 2 = US customary). */
		if (item == _NL_MEASUREMENT_MEASUREMENT) return "\1";
		if (item == _NL_MEASUREMENT_CODESET)     return codeset_for(loc);
		return "";
	case LC_IDENTIFICATION:
		if (item == _NL_IDENTIFICATION_CODESET) return codeset_for(loc);
		return "";
	default:
		return "";
	}

	for (; idx; idx--, str++)
		for (; *str; str++);
	if (cat != LC_NUMERIC && *str)
		str = LCTRANS(str, cat, loc);
	return (char *)str;
}

char *__nl_langinfo(nl_item item)
{
	return __nl_langinfo_l(item, CURRENT_LOCALE);
}

weak_alias(__nl_langinfo, nl_langinfo);
weak_alias(__nl_langinfo_l, nl_langinfo_l);
