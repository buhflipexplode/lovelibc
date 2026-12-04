#ifndef _LIBGEN_H
#define _LIBGEN_H

#ifdef __cplusplus
extern "C" {
#endif

char *dirname(char *);
char *__xpg_basename(char *);
#undef basename
#define basename __xpg_basename

#ifdef __cplusplus
}
#endif

#endif
