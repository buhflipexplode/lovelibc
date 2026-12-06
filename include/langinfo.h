#ifndef _LANGINFO_H
#define _LANGINFO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>
#include <nl_types.h>

#define __NEED_locale_t

#include <bits/alltypes.h>

#define ABDAY_1 0x20000
#define ABDAY_2 0x20001
#define ABDAY_3 0x20002
#define ABDAY_4 0x20003
#define ABDAY_5 0x20004
#define ABDAY_6 0x20005
#define ABDAY_7 0x20006

#define DAY_1 0x20007
#define DAY_2 0x20008
#define DAY_3 0x20009
#define DAY_4 0x2000A
#define DAY_5 0x2000B
#define DAY_6 0x2000C
#define DAY_7 0x2000D

#define ABMON_1 0x2000E
#define ABMON_2 0x2000F
#define ABMON_3 0x20010
#define ABMON_4 0x20011
#define ABMON_5 0x20012
#define ABMON_6 0x20013
#define ABMON_7 0x20014
#define ABMON_8 0x20015
#define ABMON_9 0x20016
#define ABMON_10 0x20017
#define ABMON_11 0x20018
#define ABMON_12 0x20019

#define MON_1 0x2001A
#define MON_2 0x2001B
#define MON_3 0x2001C
#define MON_4 0x2001D
#define MON_5 0x2001E
#define MON_6 0x2001F
#define MON_7 0x20020
#define MON_8 0x20021
#define MON_9 0x20022
#define MON_10 0x20023
#define MON_11 0x20024
#define MON_12 0x20025

#define AM_STR 0x20026
#define PM_STR 0x20027

#define D_T_FMT 0x20028
#define D_FMT 0x20029
#define T_FMT 0x2002A
#define T_FMT_AMPM 0x2002B

#define ERA 0x2002C
#define ERA_D_FMT 0x2002E
#define ALT_DIGITS 0x2002F
#define ERA_D_T_FMT 0x20030
#define ERA_T_FMT 0x20031

#define CODESET 14

#define CRNCYSTR 0x4000F

#define RADIXCHAR 0x10000
#define THOUSEP 0x10001
#define YESEXPR 0x50000
#define NOEXPR 0x50001

#define _NL_LOCALE_NAME(cat) (((cat)<<16) | 0xffff)

#if defined(_GNU_SOURCE)
#define _NL_CTYPE_CODESET_NAME CODESET
#define _NL_MONETARY_CRNCYSTR  CRNCYSTR
#define NL_LOCALE_NAME(cat) _NL_LOCALE_NAME(cat)
#define _NL_PAPER_HEIGHT  0x70000
#define _NL_PAPER_WIDTH   0x70001
#define _NL_PAPER_CODESET 0x70002

#define _NL_NAME_NAME_FMT   0x80000
#define _NL_NAME_NAME_GEN   0x80001
#define _NL_NAME_NAME_MR    0x80002
#define _NL_NAME_NAME_MRS   0x80003
#define _NL_NAME_NAME_MISS  0x80004
#define _NL_NAME_NAME_MS    0x80005
#define _NL_NAME_CODESET    0x80006

#define _NL_ADDRESS_POSTAL_FMT   0x90000
#define _NL_ADDRESS_COUNTRY_NAME 0x90001
#define _NL_ADDRESS_COUNTRY_POST 0x90002
#define _NL_ADDRESS_COUNTRY_AB2  0x90003
#define _NL_ADDRESS_COUNTRY_AB3  0x90004
#define _NL_ADDRESS_COUNTRY_CAR  0x90005
#define _NL_ADDRESS_COUNTRY_NUM  0x90006
#define _NL_ADDRESS_COUNTRY_ISBN 0x90007
#define _NL_ADDRESS_LANG_NAME    0x90008
#define _NL_ADDRESS_LANG_AB      0x90009
#define _NL_ADDRESS_LANG_TERM    0x9000a
#define _NL_ADDRESS_LANG_LIB     0x9000b
#define _NL_ADDRESS_CODESET      0x9000c

#define _NL_TELEPHONE_TEL_INT_FMT 0xa0000
#define _NL_TELEPHONE_TEL_DOM_FMT 0xa0001
#define _NL_TELEPHONE_INT_SELECT  0xa0002
#define _NL_TELEPHONE_INT_PREFIX  0xa0003
#define _NL_TELEPHONE_CODESET     0xa0004

#define _NL_MEASUREMENT_MEASUREMENT 0xb0000
#define _NL_MEASUREMENT_CODESET     0xb0001

#define _NL_IDENTIFICATION_TITLE        0xc0000
#define _NL_IDENTIFICATION_SOURCE       0xc0001
#define _NL_IDENTIFICATION_ADDRESS      0xc0002
#define _NL_IDENTIFICATION_CONTACT      0xc0003
#define _NL_IDENTIFICATION_EMAIL        0xc0004
#define _NL_IDENTIFICATION_TEL          0xc0005
#define _NL_IDENTIFICATION_FAX          0xc0006
#define _NL_IDENTIFICATION_LANGUAGE     0xc0007
#define _NL_IDENTIFICATION_TERRITORY    0xc0008
#define _NL_IDENTIFICATION_AUDIENCE     0xc0009
#define _NL_IDENTIFICATION_APPLICATION  0xc000a
#define _NL_IDENTIFICATION_ABBREVIATION 0xc000b
#define _NL_IDENTIFICATION_REVISION     0xc000c
#define _NL_IDENTIFICATION_DATE         0xc000d
#define _NL_IDENTIFICATION_CATEGORY     0xc000e
#define _NL_IDENTIFICATION_CODESET      0xc000f
#endif

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define YESSTR 0x50002
#define NOSTR 0x50003
#endif

char *nl_langinfo(nl_item);
char *nl_langinfo_l(nl_item, locale_t);

#ifdef __cplusplus
}
#endif

#endif
