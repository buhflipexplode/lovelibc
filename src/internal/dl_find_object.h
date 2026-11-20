#ifndef DL_FIND_OBJECT_H
#define DL_FIND_OBJECT_H

#include <dlfcn.h>
#include <elf.h>
#include <stdint.h>

static inline int __dl_match_phdrs(uintptr_t addr, uintptr_t base,
	const void *phdr, size_t phnum, size_t phentsize,
	struct link_map *lm, struct dl_find_object *out)
{
	const char *p = phdr;
	size_t i;
	uintptr_t min_start = UINTPTR_MAX;
	uintptr_t max_end = 0;
	void *eh_frame = 0;
	void *sframe = 0;
	int hit = 0;
#if DLFO_STRUCT_HAS_EH_COUNT
	int eh_count = 0;
#endif

	if (!p || !phnum) return -1;

	for (i = 0; i < phnum; i++, p += phentsize) {
#if UINTPTR_MAX == 0xffffffff
		const Elf32_Phdr *ph = (const void *)p;
#else
		const Elf64_Phdr *ph = (const void *)p;
#endif
		if (ph->p_type == PT_LOAD) {
			if (!ph->p_memsz) continue;
			uintptr_t seg_start = base + (uintptr_t)ph->p_vaddr;
			uintptr_t seg_end = seg_start + (uintptr_t)ph->p_memsz;
			if (seg_start < min_start) min_start = seg_start;
			if (seg_end > max_end) max_end = seg_end;
			if (addr - seg_start < (uintptr_t)ph->p_memsz)
				hit = 1;
		} else if (ph->p_type == DLFO_EH_SEGMENT_TYPE) {
			eh_frame = (void *)(base + (uintptr_t)ph->p_vaddr);
#if DLFO_STRUCT_HAS_EH_COUNT
			eh_count = (int)(ph->p_memsz / 8);
#endif
		} else if (ph->p_type == PT_GNU_SFRAME) {
			sframe = (void *)(base + (uintptr_t)ph->p_vaddr);
		}
	}

	if (!hit) return -1;

	*out = (struct dl_find_object){0};
	out->dlfo_flags = sframe ? DLFO_FLAG_SFRAME : 0;
	out->dlfo_map_start = (void *)min_start;
	out->dlfo_map_end = (void *)max_end;
	out->dlfo_link_map = lm;
	out->dlfo_eh_frame = eh_frame;
#if DLFO_STRUCT_HAS_EH_COUNT
	out->dlfo_eh_count = eh_count;
#endif
	out->dlfo_sframe = sframe;
	return 0;
}

#endif
