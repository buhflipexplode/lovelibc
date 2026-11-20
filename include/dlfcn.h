#ifndef	_DLFCN_H
#define	_DLFCN_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>

#define RTLD_LAZY   1
#define RTLD_NOW    2
#define RTLD_NOLOAD 4
#define RTLD_DEEPBIND 8
#define RTLD_NODELETE 4096
#define RTLD_GLOBAL 256
#define RTLD_LOCAL  0

#define RTLD_NEXT    ((void *)-1)
#define RTLD_DEFAULT ((void *)0)

#define RTLD_DI_LINKMAP 2

int    dlclose(void *);
char  *dlerror(void);
void  *dlopen(const char *, int);
void  *dlsym(void *__restrict, const char *__restrict);

#if defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
typedef struct {
	const char *dli_fname;
	void *dli_fbase;
	const char *dli_sname;
	void *dli_saddr;
} Dl_info;
int dladdr(const void *, Dl_info *);
int dlinfo(void *, int, void *);
#endif

#ifdef _GNU_SOURCE
#define __NEED_size_t
#include <bits/alltypes.h>

#ifndef __DEFINED_Lmid_t
typedef long int Lmid_t;
#define __DEFINED_Lmid_t
#endif
#define LM_ID_BASE 0
#define LM_ID_NEWLM (-1)

void *dlmopen(Lmid_t, const char *, int);

#define RTLD_DI_LMID 1
#define RTLD_DI_CONFIGADDR 3
#define RTLD_DI_SERINFO 4
#define RTLD_DI_SERINFOSIZE 5
#define RTLD_DI_ORIGIN 6
#define RTLD_DI_PROFILENAME 7
#define RTLD_DI_PROFILEOUT 8
#define RTLD_DI_TLS_MODID 9
#define RTLD_DI_TLS_DATA 10
#define RTLD_DI_PHDR 11
#define RTLD_DI_ORIGIN_PATH 12
#define RTLD_DI_MAX 12

typedef struct {
	char *dls_name;
	unsigned int dls_flags;
} Dl_serpath;

typedef struct {
	size_t dls_size;
	unsigned int dls_cnt;
	Dl_serpath dls_serpath[1];
} Dl_serinfo;

#define RTLD_DL_SYMENT  1
#define RTLD_DL_LINKMAP 2

void *dlvsym(void *__restrict, const char *__restrict, const char *__restrict);
int dladdr1(const void *, Dl_info *, void **, int);

#include <elf.h>

struct link_map;

#if defined(__i386__)
#define DLFO_STRUCT_HAS_EH_DBASE 1
#define DLFO_STRUCT_HAS_EH_COUNT 0
#define DLFO_EH_SEGMENT_TYPE PT_GNU_EH_FRAME
#elif defined(__arm__) && !defined(__aarch64__)
#define DLFO_STRUCT_HAS_EH_DBASE 0
#define DLFO_STRUCT_HAS_EH_COUNT 1
#define DLFO_EH_SEGMENT_TYPE PT_ARM_EXIDX
#else
#define DLFO_STRUCT_HAS_EH_DBASE 0
#define DLFO_STRUCT_HAS_EH_COUNT 0
#define DLFO_EH_SEGMENT_TYPE PT_GNU_EH_FRAME
#endif

#define DLFO_FLAG_SFRAME ((__extension__ 1ULL) << 0)

struct dl_find_object {
	__extension__ unsigned long long int dlfo_flags;
	void *dlfo_map_start;
	void *dlfo_map_end;
	struct link_map *dlfo_link_map;
	void *dlfo_eh_frame;
#if DLFO_STRUCT_HAS_EH_DBASE
	void *dlfo_eh_dbase;
#if defined(__SIZEOF_POINTER__) && __SIZEOF_POINTER__ == 4
	unsigned int __dlfo_eh_dbase_pad;
#endif
#endif
#if DLFO_STRUCT_HAS_EH_COUNT
	int dlfo_eh_count;
	unsigned int __dlfo_eh_count_pad;
#endif
	void *dlfo_sframe;
#if defined(__SIZEOF_POINTER__) && __SIZEOF_POINTER__ == 4
	unsigned int __dlfo_sframe_pad;
#endif
	__extension__ unsigned long long int __dlfo_reserved[6];
};

int _dl_find_object(void *, struct dl_find_object *);
#endif

#if _REDIR_TIME64
__REDIR(dlsym, __dlsym_time64);
#ifdef _GNU_SOURCE
__REDIR(dlvsym, __dlvsym_time64);
#endif
#endif

#ifdef __cplusplus
}
#endif

#endif
