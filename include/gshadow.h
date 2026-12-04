#ifndef _GSHADOW_H
#define _GSHADOW_H

#ifdef __cplusplus
extern "C" {
#endif

#define __NEED_FILE
#define __NEED_size_t

#include <bits/alltypes.h>

#define _PATH_GSHADOW "/etc/gshadow"

struct sgrp {
	char *sg_namp;
	char *sg_passwd;
	char **sg_adm;
	char **sg_mem;
};

void setsgent(void);
void endsgent(void);
struct sgrp *getsgent(void);
struct sgrp *getsgnam(const char *);
struct sgrp *sgetsgent(const char *);
struct sgrp *fgetsgent(FILE *);
int putsgent(const struct sgrp *, FILE *);

int getsgent_r(struct sgrp *, char *, size_t, struct sgrp **);
int getsgnam_r(const char *, struct sgrp *, char *, size_t, struct sgrp **);
int sgetsgent_r(const char *, struct sgrp *, char *, size_t, struct sgrp **);
int fgetsgent_r(FILE *, struct sgrp *, char *, size_t, struct sgrp **);

#ifdef __cplusplus
}
#endif

#endif
