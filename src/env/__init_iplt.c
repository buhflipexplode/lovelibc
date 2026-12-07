#include <elf.h>
#include <stddef.h>
#include <stdint.h>
#include "atomic.h"
#include "dynlink.h"
#include "ifunc.h"
#include "libc.h"

#if UINTPTR_MAX == 0xffffffff
typedef Elf32_Rel Rel;
typedef Elf32_Rela Rela;
#else
typedef Elf64_Rel Rel;
typedef Elf64_Rela Rela;
#endif

extern weak const Rel __rel_iplt_start[], __rel_iplt_end[];
extern weak const Rela __rela_iplt_start[], __rela_iplt_end[];
extern weak hidden const size_t _DYNAMIC[];

static int overlaps(uintptr_t a_start, uintptr_t a_end, uintptr_t b_start, uintptr_t b_end)
{
	return b_start < b_end && a_start < b_end && a_end > b_start;
}

static void apply_irel_rel(const Rel *start, const Rel *end, size_t base, int strict_iplt)
{
	for (const Rel *r = start; r < end; r++) {
		int type = R_TYPE(r->r_info);
		if (type == REL_NONE) continue;
		if (type != REL_IRELATIVE) {
			if (strict_iplt) a_crash();
			continue;
		}
		size_t *reloc_addr = (size_t *)(base + r->r_offset);
		size_t addend = *reloc_addr;
		void *impl = __call_ifunc_resolver(base + addend);
		if (!impl) a_crash();
		*reloc_addr = (size_t)impl;
	}
}

static void apply_irel_rela(const Rela *start, const Rela *end, size_t base, int strict_iplt)
{
	for (const Rela *r = start; r < end; r++) {
		int type = R_TYPE(r->r_info);
		if (type == REL_NONE) continue;
		if (type != REL_IRELATIVE && type != REL_JMP_IREL) {
			if (strict_iplt) a_crash();
			continue;
		}
		size_t *reloc_addr = (size_t *)(base + r->r_offset);
		void *impl = __call_ifunc_resolver(base + r->r_addend);
		if (!impl) a_crash();
#if defined(__powerpc64__) && (!defined(_CALL_ELF) || _CALL_ELF < 2)
		if (type == REL_JMP_IREL) {
			reloc_addr[0] = ((size_t *)impl)[0];
			reloc_addr[1] = ((size_t *)impl)[1];
			continue;
		}
#endif
		*reloc_addr = (size_t)impl;
	}
}

/* Resolve STT_GNU_IFUNC / R_*_IRELATIVE relocations in static and static-PIE
 * binaries before TLS or SSP setup. Static-PIE links emit IRELATIVE entries in
 * DT_REL{,A}/DT_JMPREL, whereas non-PIE static links expose __rel{,a}_iplt_*;
 * range overlap checks ensure neither table is applied twice. */
static void static_init_iplt(size_t *aux)
{
	size_t base = 0;
	uintptr_t rel_s = 0, rel_e = 0;
	uintptr_t rela_s = 0, rela_e = 0;
	uintptr_t jmprel_s = 0, jmprel_e = 0;
	size_t pltrel = 0;

	if (_DYNAMIC) {
		unsigned char *p = (void *)aux[AT_PHDR];
		size_t n = aux[AT_PHNUM];
		size_t phent = aux[AT_PHENT];
		for (; n; n--, p += phent) {
			Phdr *phdr = (void *)p;
			if (phdr->p_type == PT_DYNAMIC) {
				base = (size_t)_DYNAMIC - phdr->p_vaddr;
				break;
			}
		}

		size_t dt_rel = 0, dt_relsz = 0;
		size_t dt_rela = 0, dt_relasz = 0;
		size_t dt_jmprel = 0, dt_pltrelsz = 0;
		for (const size_t *v = _DYNAMIC; v[0]; v += 2) {
			switch (v[0]) {
			case DT_REL: dt_rel = v[1]; break;
			case DT_RELSZ: dt_relsz = v[1]; break;
			case DT_RELA: dt_rela = v[1]; break;
			case DT_RELASZ: dt_relasz = v[1]; break;
			case DT_JMPREL: dt_jmprel = v[1]; break;
			case DT_PLTRELSZ: dt_pltrelsz = v[1]; break;
			case DT_PLTREL: pltrel = v[1]; break;
			}
		}

		if (dt_rel && dt_relsz) {
			rel_s = base + dt_rel;
			rel_e = rel_s + dt_relsz;
			apply_irel_rel((const Rel *)rel_s, (const Rel *)rel_e, base, 0);
		}
		if (dt_rela && dt_relasz) {
			rela_s = base + dt_rela;
			rela_e = rela_s + dt_relasz;
			apply_irel_rela((const Rela *)rela_s, (const Rela *)rela_e, base, 0);
		}
		if (dt_jmprel && dt_pltrelsz) {
			jmprel_s = base + dt_jmprel;
			jmprel_e = jmprel_s + dt_pltrelsz;
			if (pltrel == DT_RELA && !overlaps(jmprel_s, jmprel_e, rela_s, rela_e))
				apply_irel_rela((const Rela *)jmprel_s, (const Rela *)jmprel_e, base, 0);
			else if (pltrel == DT_REL && !overlaps(jmprel_s, jmprel_e, rel_s, rel_e))
				apply_irel_rel((const Rel *)jmprel_s, (const Rel *)jmprel_e, base, 0);
		}
	}

	if (__rel_iplt_start < __rel_iplt_end) {
		uintptr_t s = (uintptr_t)__rel_iplt_start;
		uintptr_t e = (uintptr_t)__rel_iplt_end;
		if (!overlaps(s, e, rel_s, rel_e) &&
		    !(pltrel == DT_REL && overlaps(s, e, jmprel_s, jmprel_e)))
			apply_irel_rel(__rel_iplt_start, __rel_iplt_end, base, 1);
	}

	if (__rela_iplt_start < __rela_iplt_end) {
		uintptr_t s = (uintptr_t)__rela_iplt_start;
		uintptr_t e = (uintptr_t)__rela_iplt_end;
		if (!overlaps(s, e, rela_s, rela_e) &&
		    !(pltrel == DT_RELA && overlaps(s, e, jmprel_s, jmprel_e)))
			apply_irel_rela(__rela_iplt_start, __rela_iplt_end, base, 1);
	}
}

weak_alias(static_init_iplt, __init_iplt);
