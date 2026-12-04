#ifndef _LINK_H
#define _LINK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>
#include <elf.h>
#define __NEED_size_t
#define __NEED_uint32_t
#ifdef _GNU_SOURCE
#define __NEED_uintptr_t
#endif
#include <bits/alltypes.h>

#if UINTPTR_MAX > 0xffffffff
#define ElfW(type) Elf64_ ## type
#else
#define ElfW(type) Elf32_ ## type
#endif

#include <bits/link.h>

struct dl_phdr_info {
	ElfW(Addr) dlpi_addr;
	const char *dlpi_name;
	const ElfW(Phdr) *dlpi_phdr;
	ElfW(Half) dlpi_phnum;
	unsigned long long int dlpi_adds;
	unsigned long long int dlpi_subs;
	size_t dlpi_tls_modid;
	void *dlpi_tls_data;
};

struct link_map {
	ElfW(Addr) l_addr;
	char *l_name;
	ElfW(Dyn) *l_ld;
	struct link_map *l_next, *l_prev;
};

struct r_debug {
	int r_version;
	struct link_map *r_map;
	ElfW(Addr) r_brk;
	enum { RT_CONSISTENT, RT_ADD, RT_DELETE } r_state;
	ElfW(Addr) r_ldbase;
};

#ifdef __cplusplus
extern "C" {
#endif
extern struct r_debug _r_debug;
#ifdef __cplusplus
}
#endif

int dl_iterate_phdr(int (*)(struct dl_phdr_info *, size_t, void *), void *);

#ifdef _GNU_SOURCE
#ifndef __DEFINED_Lmid_t
typedef long int Lmid_t;
#define __DEFINED_Lmid_t
#endif

#ifndef LAV_CURRENT
#define LAV_CURRENT 2
#endif

#define LA_ACT_CONSISTENT 0
#define LA_ACT_ADD        1
#define LA_ACT_DELETE     2

#define LA_SER_ORIG       0x01
#define LA_SER_LIBPATH    0x02
#define LA_SER_RUNPATH    0x04
#define LA_SER_CONFIG     0x08
#define LA_SER_DEFAULT    0x40
#define LA_SER_SECURE     0x80

#define LA_FLG_BINDTO     0x01
#define LA_FLG_BINDFROM   0x02

#define LA_SYMB_NOPLTENTER 0x01
#define LA_SYMB_NOPLTEXIT  0x02
#define LA_SYMB_STRUCTCALL 0x04
#define LA_SYMB_DLSYM      0x08
#define LA_SYMB_ALTVALUE   0x10

unsigned int la_version(unsigned int);
void la_activity(uintptr_t *, unsigned int);
char *la_objsearch(const char *, uintptr_t *, unsigned int);
unsigned int la_objopen(struct link_map *, Lmid_t, uintptr_t *);
void la_preinit(uintptr_t *);
uintptr_t la_symbind32(Elf32_Sym *, unsigned int, uintptr_t *, uintptr_t *, unsigned int *, const char *);
uintptr_t la_symbind64(Elf64_Sym *, unsigned int, uintptr_t *, uintptr_t *, unsigned int *, const char *);
unsigned int la_objclose(uintptr_t *);
#endif

#ifdef __cplusplus
}
#endif

#endif
