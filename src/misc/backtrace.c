#define _GNU_SOURCE
#include <execinfo.h>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "syscall.h"
#include "libc.h"

enum {
	BT_MIN_VALID_ADDR = 4096
};

#ifdef __x86_64__

/*
 * DWARF Exception Header pointer-encoding bytes (LSB / .eh_frame_hdr spec):
 *   - Low nibble (0x0f): value format (fixed width or LEB128).
 *   - High nibble (0x70): base address application (absolute, PC-relative to
 *     the encoded field itself, or data-relative to .eh_frame_hdr start).
 *   - Bit 0x80 (DW_EH_PE_indirect): dereference the computed address once.
 */
#define DW_EH_PE_absptr      0x00
#define DW_EH_PE_uleb128     0x01
#define DW_EH_PE_udata2      0x02
#define DW_EH_PE_udata4      0x03
#define DW_EH_PE_udata8      0x04
#define DW_EH_PE_sleb128     0x09
#define DW_EH_PE_sdata2      0x0a
#define DW_EH_PE_sdata4      0x0b
#define DW_EH_PE_sdata8      0x0c
#define DW_EH_PE_FORMAT_MASK 0x0f

#define DW_EH_PE_pcrel       0x10
#define DW_EH_PE_textrel     0x20
#define DW_EH_PE_datarel     0x30
#define DW_EH_PE_funcrel     0x40
#define DW_EH_PE_APPL_MASK   0x70

#define DW_EH_PE_indirect    0x80
#define DW_EH_PE_omit        0xff

/* DWARF Call Frame Information primary (top-2-bit) and extended opcodes. */
#define DW_CFA_PRIMARY_MASK       0xc0
#define DW_CFA_PRIMARY_ARG_MASK   0x3f
#define DW_CFA_advance_loc        0x40
#define DW_CFA_offset             0x80
#define DW_CFA_restore            0xc0

#define DW_CFA_nop                0x00
#define DW_CFA_set_loc            0x01
#define DW_CFA_advance_loc1       0x02
#define DW_CFA_advance_loc2       0x03
#define DW_CFA_advance_loc4       0x04
#define DW_CFA_offset_extended    0x05
#define DW_CFA_restore_extended   0x06
#define DW_CFA_undefined          0x07
#define DW_CFA_same_value         0x08
#define DW_CFA_register           0x09
#define DW_CFA_remember_state     0x0a
#define DW_CFA_restore_state      0x0b
#define DW_CFA_def_cfa            0x0c
#define DW_CFA_def_cfa_register   0x0d
#define DW_CFA_def_cfa_offset     0x0e
#define DW_CFA_def_cfa_expression 0x0f
#define DW_CFA_expression         0x10
#define DW_CFA_offset_extended_sf 0x11
#define DW_CFA_def_cfa_sf         0x12
#define DW_CFA_def_cfa_offset_sf  0x13
#define DW_CFA_val_offset         0x14
#define DW_CFA_val_offset_sf      0x15
#define DW_CFA_val_expression     0x16
#define DW_CFA_GNU_args_size      0x2e

/* DWARF expression opcodes DW_OP_breg0..DW_OP_breg31: regN + sleb128 offset. */
#define DW_OP_breg0  0x70
#define DW_OP_breg31 0x8f

/* x86_64 SysV ABI DWARF register numbers: 0..15 GPRs (6=%rbp, 7=%rsp), 16=RA. */
enum {
	DW_REG_RBP          = 6,
	DW_REG_RSP          = 7,
	BT_NREGS            = 17,
	CFA_STATE_STACK_MAX = 4
};

#define EH_EXTENDED_LEN_MARKER 0xffffffffU
#define BT_MAX_CFA_STEP        0x1000000ULL /* 16 MiB sanity cap per frame */
#define BT_MAX_FP_STEP         0x100000UL   /* 1 MiB cap for %rbp fallback */

enum {
	RULE_UNSET = 0,
	RULE_UNDEFINED,
	RULE_SAME,
	RULE_OFFSET,
	RULE_VAL_OFFSET,
	RULE_REGISTER
};

struct cfa_state {
	uint64_t cfa_reg;
	int64_t cfa_off;
	uint8_t cfa_valid;
	uint8_t rule[BT_NREGS];
	int64_t val[BT_NREGS];
};

struct bt_regs {
	uint64_t r[BT_NREGS];
	uint8_t valid[BT_NREGS];
};

struct cie_info {
	uintptr_t code_align;
	intptr_t data_align;
	uintptr_t ra_col;
	uint8_t fde_enc;
	int is_signal;
	const uint8_t *insns;
	const uint8_t *end;
};

/*
 * LEB128 variable-length integer decoding: each byte carries 7 low data bits
 * and continuation bit 0x80. Signed LEB128 sign-extends from bit 0x40 of the
 * final byte.
 */
static uintptr_t read_uleb128(const uint8_t **pp)
{
	uintptr_t res = 0;
	unsigned shift = 0;
	const uint8_t *p = *pp;
	uint8_t b;
	do {
		b = *p++;
		if (shift < sizeof(res) * 8)
			res |= (uintptr_t)(b & 0x7f) << shift;
		shift += 7;
	} while (b & 0x80);
	*pp = p;
	return res;
}

static intptr_t read_sleb128(const uint8_t **pp)
{
	uintptr_t res = 0;
	unsigned shift = 0;
	const uint8_t *p = *pp;
	uint8_t b;
	do {
		b = *p++;
		if (shift < sizeof(res) * 8)
			res |= (uintptr_t)(b & 0x7f) << shift;
		shift += 7;
	} while (b & 0x80);
	*pp = p;
	if ((b & 0x40) && shift < sizeof(res) * 8)
		res |= (~(uintptr_t)0) << shift;
	return (intptr_t)res;
}

static uint16_t read_u16(const uint8_t *p)
{
	uint16_t v;
	memcpy(&v, p, sizeof(v));
	return v;
}

static uint32_t read_u32(const uint8_t *p)
{
	uint32_t v;
	memcpy(&v, p, sizeof(v));
	return v;
}

static uint64_t read_u64(const uint8_t *p)
{
	uint64_t v;
	memcpy(&v, p, sizeof(v));
	return v;
}

static uintptr_t read_enc(const uint8_t **pp, uint8_t enc, const uint8_t *datarel_base)
{
	const uint8_t *p = *pp;
	uintptr_t field_addr = (uintptr_t)p;
	uintptr_t val = 0;

	if (enc == DW_EH_PE_omit)
		return 0;

	switch (enc & DW_EH_PE_FORMAT_MASK) {
	case DW_EH_PE_absptr:
		memcpy(&val, p, sizeof(val));
		p += sizeof(val);
		break;
	case DW_EH_PE_uleb128:
		val = read_uleb128(&p);
		break;
	case DW_EH_PE_udata2:
		val = read_u16(p);
		p += 2;
		break;
	case DW_EH_PE_udata4:
		val = read_u32(p);
		p += 4;
		break;
	case DW_EH_PE_udata8:
		val = (uintptr_t)read_u64(p);
		p += 8;
		break;
	case DW_EH_PE_sleb128:
		val = (uintptr_t)read_sleb128(&p);
		break;
	case DW_EH_PE_sdata2:
		val = (uintptr_t)(intptr_t)(int16_t)read_u16(p);
		p += 2;
		break;
	case DW_EH_PE_sdata4:
		val = (uintptr_t)(intptr_t)(int32_t)read_u32(p);
		p += 4;
		break;
	case DW_EH_PE_sdata8:
		val = (uintptr_t)(int64_t)read_u64(p);
		p += 8;
		break;
	default:
		return 0;
	}
	*pp = p;

	switch (enc & DW_EH_PE_APPL_MASK) {
	case DW_EH_PE_absptr:
		break;
	case DW_EH_PE_pcrel:
		val += field_addr;
		break;
	case DW_EH_PE_datarel:
		val += (uintptr_t)datarel_base;
		break;
	default:
		return 0;
	}

	if ((enc & DW_EH_PE_indirect) && val >= BT_MIN_VALID_ADDR)
		memcpy(&val, (const void *)val, sizeof(val));
	return val;
}

static size_t enc_fixed_size(uint8_t enc)
{
	switch (enc & DW_EH_PE_FORMAT_MASK) {
	case DW_EH_PE_absptr:
		return sizeof(uintptr_t);
	case DW_EH_PE_udata2:
	case DW_EH_PE_sdata2:
		return 2;
	case DW_EH_PE_udata4:
	case DW_EH_PE_sdata4:
		return 4;
	case DW_EH_PE_udata8:
	case DW_EH_PE_sdata8:
		return 8;
	default:
		return 0;
	}
}

static const uint8_t *read_eh_record(const uint8_t *rec, const uint8_t **end_out,
                                     const uint8_t **id_ptr_out, uint32_t *id_out)
{
	uint64_t len = read_u32(rec);
	const uint8_t *p = rec + 4;
	if (len == 0)
		return 0;
	if (len == EH_EXTENDED_LEN_MARKER) {
		len = read_u64(p);
		p += 8;
	}
	*end_out = p + len;
	*id_ptr_out = p;
	*id_out = read_u32(p);
	return p + 4;
}

/*
 * Parse a Common Information Entry (CIE) body and its 'z' augmentation string:
 *   'L': 1-byte LSDA encoding
 *   'P': 1-byte encoding + encoded personality routine pointer
 *   'R': 1-byte FDE code-pointer encoding
 *   'S': signal-trampoline frame marker (exact PC rather than PC - 1)
 */
static int parse_cie_body(const uint8_t *cp, const uint8_t *cie_end,
                          struct cie_info *out, int *has_z_aug)
{
	if (cp >= cie_end)
		return 0;
	uint8_t ver = *cp++;
	const char *aug = (const char *)cp;
	while (cp < cie_end && *cp++)
		;
	if (ver >= 4)
		cp += 2; /* address_size + segment_selector_size */

	out->code_align = read_uleb128(&cp);
	out->data_align = read_sleb128(&cp);
	out->ra_col = (ver == 1) ? *cp++ : read_uleb128(&cp);
	out->fde_enc = DW_EH_PE_absptr;
	out->is_signal = 0;
	*has_z_aug = (aug[0] == 'z');

	if (aug[0] == 'z') {
		uintptr_t alen = read_uleb128(&cp);
		const uint8_t *aend = cp + alen;
		if (aend > cie_end)
			return 0;
		for (const char *a = aug + 1; *a && cp < aend; a++) {
			if (*a == 'L') {
				cp++;
			} else if (*a == 'P') {
				uint8_t penc = *cp++;
				read_enc(&cp, penc, 0);
			} else if (*a == 'R') {
				out->fde_enc = *cp++;
			} else if (*a == 'S') {
				out->is_signal = 1;
			}
		}
		cp = aend;
	}

	out->insns = cp;
	out->end = cie_end;
	return cp <= cie_end;
}

struct fde_match {
	uintptr_t target_pc;
	const uint8_t *fde;
	int found;
};

static int find_fde_cb(struct dl_phdr_info *info, size_t size, void *data)
{
	struct fde_match *m = data;
	const ElfW(Phdr) *eh_phdr = 0;
	int in_exec = 0;

	(void)size;
	for (size_t i = 0; i < info->dlpi_phnum; i++) {
		const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
		if (ph->p_type == PT_LOAD && (ph->p_flags & PF_X)) {
			uintptr_t seg_start = info->dlpi_addr + ph->p_vaddr;
			uintptr_t seg_end = seg_start + ph->p_memsz;
			if (m->target_pc >= seg_start && m->target_pc < seg_end)
				in_exec = 1;
		} else if (ph->p_type == PT_GNU_EH_FRAME) {
			eh_phdr = ph;
		}
	}
	if (!in_exec || !eh_phdr)
		return 0;

	const uint8_t *hdr = (const uint8_t *)(info->dlpi_addr + eh_phdr->p_vaddr);
	if (hdr[0] != 1)
		return 0;

	uint8_t eh_ptr_enc = hdr[1];
	uint8_t fde_cnt_enc = hdr[2];
	uint8_t table_enc = hdr[3];
	const uint8_t *p = hdr + 4;
	uintptr_t eh_frame = read_enc(&p, eh_ptr_enc, hdr);
	uintptr_t fde_cnt = (fde_cnt_enc == DW_EH_PE_omit) ? 0 : read_enc(&p, fde_cnt_enc, hdr);
	size_t fsz = enc_fixed_size(table_enc);

	/* Fast O(log N) binary search over the sorted PT_GNU_EH_FRAME table. */
	if (fsz && fde_cnt > 0 && table_enc != DW_EH_PE_omit) {
		uintptr_t lo = 0, hi = fde_cnt;
		size_t stride = 2 * fsz;
		while (lo < hi) {
			uintptr_t mid = lo + (hi - lo) / 2;
			const uint8_t *ep = p + mid * stride;
			uintptr_t loc = read_enc(&ep, table_enc, hdr);
			if (loc <= m->target_pc)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (lo > 0) {
			const uint8_t *ep = p + (lo - 1) * stride + fsz;
			uintptr_t fde_addr = read_enc(&ep, table_enc, hdr);
			if (fde_addr >= BT_MIN_VALID_ADDR) {
				m->fde = (const uint8_t *)fde_addr;
				m->found = 1;
			}
		}
		return 1;
	}

	/* Linear .eh_frame walk fallback when the binary-search table is omitted. */
	if (eh_frame >= BT_MIN_VALID_ADDR) {
		const uint8_t *cur = (const uint8_t *)eh_frame;
		const uint8_t *last_cie = 0;
		struct cie_info cie = { .fde_enc = DW_EH_PE_absptr };
		int dummy_z = 0;

		for (;;) {
			const uint8_t *end, *id_ptr, *body;
			uint32_t id;
			body = read_eh_record(cur, &end, &id_ptr, &id);
			if (!body)
				break;
			if (id == 0) {
				if (parse_cie_body(body, end, &cie, &dummy_z))
					last_cie = cur;
				else
					last_cie = 0;
			} else if (last_cie && last_cie == id_ptr - id) {
				const uint8_t *fp = body;
				uintptr_t pc0 = read_enc(&fp, cie.fde_enc, 0);
				uintptr_t rng = read_enc(&fp, cie.fde_enc & DW_EH_PE_FORMAT_MASK, 0);
				if (m->target_pc >= pc0 && m->target_pc < pc0 + rng) {
					m->fde = cur;
					m->found = 1;
					return 1;
				}
			}
			cur = end;
		}
	}
	return 1;
}

static int exec_cfa_program(const uint8_t *p, const uint8_t *end, uintptr_t *loc,
                            uintptr_t target_pc, uintptr_t code_align,
                            intptr_t data_align, uint8_t fde_enc,
                            struct cfa_state *st, const struct cfa_state *init_st)
{
	struct cfa_state stack[CFA_STATE_STACK_MAX];
	int sp = 0;

	while (p < end && *loc <= target_pc) {
		uint8_t op = *p++;
		uint8_t hi = op & DW_CFA_PRIMARY_MASK;
		uint8_t lo = op & DW_CFA_PRIMARY_ARG_MASK;

		if (hi == DW_CFA_advance_loc) {
			*loc += (uintptr_t)lo * code_align;
		} else if (hi == DW_CFA_offset) {
			uintptr_t off = read_uleb128(&p);
			if (lo < BT_NREGS) {
				st->rule[lo] = RULE_OFFSET;
				st->val[lo] = (int64_t)off * data_align;
			}
		} else if (hi == DW_CFA_restore) {
			if (lo < BT_NREGS && init_st) {
				st->rule[lo] = init_st->rule[lo];
				st->val[lo] = init_st->val[lo];
			}
		} else switch (op) {
		case DW_CFA_nop:
			break;
		case DW_CFA_set_loc:
			*loc = read_enc(&p, fde_enc, 0);
			break;
		case DW_CFA_advance_loc1:
			*loc += (uintptr_t)(*p++) * code_align;
			break;
		case DW_CFA_advance_loc2:
			*loc += (uintptr_t)read_u16(p) * code_align;
			p += 2;
			break;
		case DW_CFA_advance_loc4:
			*loc += (uintptr_t)read_u32(p) * code_align;
			p += 4;
			break;
		case DW_CFA_offset_extended: {
			uintptr_t reg = read_uleb128(&p);
			uintptr_t off = read_uleb128(&p);
			if (reg < BT_NREGS) {
				st->rule[reg] = RULE_OFFSET;
				st->val[reg] = (int64_t)off * data_align;
			}
			break;
		}
		case DW_CFA_restore_extended: {
			uintptr_t reg = read_uleb128(&p);
			if (reg < BT_NREGS && init_st) {
				st->rule[reg] = init_st->rule[reg];
				st->val[reg] = init_st->val[reg];
			}
			break;
		}
		case DW_CFA_undefined: {
			uintptr_t reg = read_uleb128(&p);
			if (reg < BT_NREGS)
				st->rule[reg] = RULE_UNDEFINED;
			break;
		}
		case DW_CFA_same_value: {
			uintptr_t reg = read_uleb128(&p);
			if (reg < BT_NREGS)
				st->rule[reg] = RULE_SAME;
			break;
		}
		case DW_CFA_register: {
			uintptr_t reg = read_uleb128(&p);
			uintptr_t r2 = read_uleb128(&p);
			if (reg < BT_NREGS) {
				st->rule[reg] = RULE_REGISTER;
				st->val[reg] = (int64_t)r2;
			}
			break;
		}
		case DW_CFA_remember_state:
			if (sp < CFA_STATE_STACK_MAX)
				stack[sp++] = *st;
			break;
		case DW_CFA_restore_state:
			if (sp > 0)
				*st = stack[--sp];
			break;
		case DW_CFA_def_cfa:
			st->cfa_reg = read_uleb128(&p);
			st->cfa_off = (int64_t)read_uleb128(&p);
			st->cfa_valid = 1;
			break;
		case DW_CFA_def_cfa_register:
			st->cfa_reg = read_uleb128(&p);
			st->cfa_valid = 1;
			break;
		case DW_CFA_def_cfa_offset:
			st->cfa_off = (int64_t)read_uleb128(&p);
			break;
		case DW_CFA_def_cfa_expression: {
			/* Recognize single-op DW_OP_bregN + sleb128 used in signal frames. */
			uintptr_t elen = read_uleb128(&p);
			if (elen >= 2 && p[0] >= DW_OP_breg0 && p[0] <= DW_OP_breg31) {
				const uint8_t *ep = p + 1;
				int64_t boff = read_sleb128(&ep);
				if (ep == p + elen) {
					st->cfa_reg = (uint64_t)(p[0] - DW_OP_breg0);
					st->cfa_off = boff;
					st->cfa_valid = 1;
				} else {
					st->cfa_valid = 0;
				}
			} else {
				st->cfa_valid = 0;
			}
			p += elen;
			break;
		}
		case DW_CFA_expression:
		case DW_CFA_val_expression: {
			(void)read_uleb128(&p);
			uintptr_t elen = read_uleb128(&p);
			p += elen;
			break;
		}
		case DW_CFA_offset_extended_sf: {
			uintptr_t reg = read_uleb128(&p);
			intptr_t off = read_sleb128(&p);
			if (reg < BT_NREGS) {
				st->rule[reg] = RULE_OFFSET;
				st->val[reg] = (int64_t)off * data_align;
			}
			break;
		}
		case DW_CFA_def_cfa_sf:
			st->cfa_reg = read_uleb128(&p);
			st->cfa_off = (int64_t)read_sleb128(&p) * data_align;
			st->cfa_valid = 1;
			break;
		case DW_CFA_def_cfa_offset_sf:
			st->cfa_off = (int64_t)read_sleb128(&p) * data_align;
			break;
		case DW_CFA_val_offset: {
			uintptr_t reg = read_uleb128(&p);
			uintptr_t off = read_uleb128(&p);
			if (reg < BT_NREGS) {
				st->rule[reg] = RULE_VAL_OFFSET;
				st->val[reg] = (int64_t)off * data_align;
			}
			break;
		}
		case DW_CFA_val_offset_sf: {
			uintptr_t reg = read_uleb128(&p);
			intptr_t off = read_sleb128(&p);
			if (reg < BT_NREGS) {
				st->rule[reg] = RULE_VAL_OFFSET;
				st->val[reg] = (int64_t)off * data_align;
			}
			break;
		}
		case DW_CFA_GNU_args_size:
			read_uleb128(&p);
			break;
		default:
			return 0;
		}
	}
	return 1;
}

static int resolve_return_pc(const struct cfa_state *st, const struct bt_regs *regs,
                             uint64_t cfa, uintptr_t ra_col, uint64_t *out_pc)
{
	if (ra_col >= BT_NREGS || st->rule[ra_col] == RULE_UNDEFINED)
		return 0;

	uint64_t next_pc = 0;
	switch (st->rule[ra_col]) {
	case RULE_OFFSET: {
		uintptr_t addr = (uintptr_t)((int64_t)cfa + st->val[ra_col]);
		if (addr < BT_MIN_VALID_ADDR)
			return 0;
		memcpy(&next_pc, (const void *)addr, sizeof(next_pc));
		break;
	}
	case RULE_REGISTER: {
		uint64_t r2 = (uint64_t)st->val[ra_col];
		if (r2 >= BT_NREGS || !regs->valid[r2])
			return 0;
		next_pc = regs->r[r2];
		break;
	}
	case RULE_UNSET: {
		uintptr_t addr = (uintptr_t)(cfa - sizeof(uint64_t));
		if (addr < BT_MIN_VALID_ADDR)
			return 0;
		memcpy(&next_pc, (const void *)addr, sizeof(next_pc));
		break;
	}
	default:
		return 0;
	}

	if (next_pc < BT_MIN_VALID_ADDR)
		return 0;
	*out_pc = next_pc;
	return 1;
}

static void apply_cfa_rules(const struct cfa_state *st, struct bt_regs *regs,
                            uint64_t cfa, uintptr_t ra_col)
{
	struct bt_regs next = *regs;
	for (size_t i = 0; i < BT_NREGS; i++) {
		if (i == DW_REG_RSP || i == ra_col)
			continue;
		switch (st->rule[i]) {
		case RULE_UNDEFINED:
			next.valid[i] = 0;
			break;
		case RULE_OFFSET: {
			uintptr_t addr = (uintptr_t)((int64_t)cfa + st->val[i]);
			if (addr >= BT_MIN_VALID_ADDR) {
				memcpy(&next.r[i], (const void *)addr, sizeof(next.r[i]));
				next.valid[i] = 1;
			} else {
				next.valid[i] = 0;
			}
			break;
		}
		case RULE_VAL_OFFSET:
			next.r[i] = (uint64_t)((int64_t)cfa + st->val[i]);
			next.valid[i] = 1;
			break;
		case RULE_REGISTER: {
			uint64_t r2 = (uint64_t)st->val[i];
			if (r2 < BT_NREGS && regs->valid[r2]) {
				next.r[i] = regs->r[r2];
				next.valid[i] = 1;
			} else {
				next.valid[i] = 0;
			}
			break;
		}
		default:
			break;
		}
	}
	next.r[DW_REG_RSP] = cfa;
	next.valid[DW_REG_RSP] = 1;
	*regs = next;
}

/*
 * Step one stack frame via DWARF CFI.
 * Returns 1 on success, 0 on clean end-of-stack, or -1 if no usable FDE
 * covers cur_pc (allowing caller to attempt %rbp frame-pointer fallback).
 *
 * Normal return addresses point immediately past a CALL instruction, which may
 * sit at the very end of a noreturn function; subtracting 1 keeps lookup_pc
 * inside the caller's FDE. Signal trampolines ('S' augmentation) have RIP set
 * directly to their first instruction by the kernel and must use cur_pc as-is.
 */
static int eh_step(struct bt_regs *regs, uintptr_t *pc_inout)
{
	uintptr_t cur_pc = *pc_inout;
	uintptr_t cur_sp = (uintptr_t)regs->r[DW_REG_RSP];
	struct fde_match m = { .target_pc = cur_pc ? cur_pc - 1 : 0 };

	if (cur_pc < BT_MIN_VALID_ADDR)
		return 0;

	dl_iterate_phdr(find_fde_cb, &m);
	if (!m.found)
		return -1;

	const uint8_t *fde_end, *fde_id_ptr, *fp;
	uint32_t cie_off;
	fp = read_eh_record(m.fde, &fde_end, &fde_id_ptr, &cie_off);
	if (!fp || cie_off == 0)
		return -1;

	const uint8_t *cie_end, *cie_id_ptr, *cp;
	uint32_t cie_id;
	cp = read_eh_record(fde_id_ptr - cie_off, &cie_end, &cie_id_ptr, &cie_id);
	if (!cp || cie_id != 0)
		return -1;

	struct cie_info cie;
	int has_z_aug = 0;
	if (!parse_cie_body(cp, cie_end, &cie, &has_z_aug))
		return -1;

	uintptr_t pc_begin = read_enc(&fp, cie.fde_enc, 0);
	uintptr_t pc_range = read_enc(&fp, cie.fde_enc & DW_EH_PE_FORMAT_MASK, 0);
	uintptr_t lookup_pc = cie.is_signal ? cur_pc : (cur_pc - 1);
	if (lookup_pc < pc_begin || lookup_pc >= pc_begin + pc_range)
		return -1;

	if (has_z_aug) {
		uintptr_t alen = read_uleb128(&fp);
		fp += alen;
	}

	struct cfa_state init_st = {0};
	uintptr_t dummy_loc = pc_begin;
	if (!exec_cfa_program(cie.insns, cie.end, &dummy_loc, (uintptr_t)-1,
	                      cie.code_align, cie.data_align, cie.fde_enc, &init_st, 0))
		return -1;

	struct cfa_state st = init_st;
	uintptr_t loc = pc_begin;
	if (!exec_cfa_program(fp, fde_end, &loc, lookup_pc,
	                      cie.code_align, cie.data_align, cie.fde_enc, &st, &init_st))
		return -1;

	if (!st.cfa_valid || st.cfa_reg >= BT_NREGS || !regs->valid[st.cfa_reg])
		return -1;

	uint64_t cfa = (uint64_t)((int64_t)regs->r[st.cfa_reg] + st.cfa_off);
	if (cfa < cur_sp || cfa - cur_sp > BT_MAX_CFA_STEP || cfa < BT_MIN_VALID_ADDR)
		return 0;

	uint64_t next_pc = 0;
	if (!resolve_return_pc(&st, regs, cfa, cie.ra_col, &next_pc))
		return 0;

	apply_cfa_rules(&st, regs, cfa, cie.ra_col);
	*pc_inout = (uintptr_t)next_pc;
	return 1;
}

static int backtrace_x86_64(void **array, int size, uintptr_t pc, uintptr_t sp, uintptr_t bp)
{
	struct bt_regs regs = {0};
	regs.r[DW_REG_RSP] = sp;
	regs.valid[DW_REG_RSP] = 1;
	regs.r[DW_REG_RBP] = bp;
	regs.valid[DW_REG_RBP] = (bp != 0);

	int count = 0;
	while (count < size && pc >= BT_MIN_VALID_ADDR) {
		array[count++] = (void *)pc;
		if (count >= size)
			break;

		int rc = eh_step(&regs, &pc);
		if (rc == 1)
			continue;
		if (rc == 0)
			break;

		/* Bounded frame-pointer fallback when JIT or hand-written asm lacks FDEs. */
		if (!regs.valid[DW_REG_RBP])
			break;
		uintptr_t fp = (uintptr_t)regs.r[DW_REG_RBP];
		uintptr_t cur_sp = (uintptr_t)regs.r[DW_REG_RSP];
		if (fp < cur_sp || (fp & (sizeof(uintptr_t) - 1)) ||
		    fp < BT_MIN_VALID_ADDR || fp - cur_sp > BT_MAX_FP_STEP)
			break;
		uintptr_t next_bp, next_pc;
		memcpy(&next_bp, (const void *)fp, sizeof(next_bp));
		memcpy(&next_pc, (const void *)(fp + sizeof(uintptr_t)), sizeof(next_pc));
		if (next_pc < BT_MIN_VALID_ADDR || next_bp == fp)
			break;
		regs.r[DW_REG_RSP] = fp + 2 * sizeof(uintptr_t);
		regs.valid[DW_REG_RSP] = 1;
		regs.r[DW_REG_RBP] = next_bp;
		regs.valid[DW_REG_RBP] = (next_bp != 0);
		pc = next_pc;
	}
	return count;
}

#else

enum {
	URC_NO_REASON    = 0,
	URC_END_OF_STACK = 5
};

#define BT_MAX_FP_STEP 0x100000UL

typedef int _Unwind_Reason_Code;
struct _Unwind_Context;
extern weak _Unwind_Reason_Code _Unwind_Backtrace(_Unwind_Reason_Code (*)(struct _Unwind_Context *, void *), void *);
extern weak uintptr_t _Unwind_GetIP(struct _Unwind_Context *);

struct unwind_arg {
	void **array;
	int size;
	int count;
	int skip;
};

static _Unwind_Reason_Code unwind_cb(struct _Unwind_Context *ctx, void *arg)
{
	struct unwind_arg *ua = arg;
	uintptr_t ip = _Unwind_GetIP(ctx);
	if (ua->skip > 0) {
		ua->skip--;
		return URC_NO_REASON;
	}
	if (!ip || ua->count >= ua->size)
		return URC_END_OF_STACK;
	ua->array[ua->count++] = (void *)ip;
	return ua->count >= ua->size ? URC_END_OF_STACK : URC_NO_REASON;
}

#endif

int __backtrace(void **array, int size)
{
	if (size <= 0 || !array)
		return 0;

#ifdef __x86_64__
	uintptr_t *fp = (uintptr_t *)__builtin_frame_address(0);
	uintptr_t caller_pc = fp[1];
	uintptr_t caller_sp = (uintptr_t)(fp + 2);
	uintptr_t caller_bp = fp[0];
	return backtrace_x86_64(array, size, caller_pc, caller_sp, caller_bp);
#else
	if (_Unwind_Backtrace && _Unwind_GetIP) {
		struct unwind_arg ua = { array, size, 0, 1 };
		_Unwind_Backtrace(unwind_cb, &ua);
		return ua.count;
	}

	uintptr_t *fp = (uintptr_t *)__builtin_frame_address(0);
	int count = 0;
	while (count < size && fp && (uintptr_t)fp >= BT_MIN_VALID_ADDR &&
	       !((uintptr_t)fp & (sizeof(uintptr_t) - 1))) {
		uintptr_t next_fp = fp[0];
		uintptr_t ret_pc = fp[1];
		if (!ret_pc)
			break;
		array[count++] = (void *)ret_pc;
		if (!next_fp || next_fp <= (uintptr_t)fp || next_fp - (uintptr_t)fp > BT_MAX_FP_STEP)
			break;
		fp = (uintptr_t *)next_fp;
	}
	return count;
#endif
}

/* --- Allocation-free symbol line formatting --- */

struct bt_fmt {
	char *buf;
	size_t cap;
	size_t pos;
};

static void fmt_putc(struct bt_fmt *f, char c)
{
	if (f->buf && f->pos + 1 < f->cap)
		f->buf[f->pos] = c;
	f->pos++;
}

static void fmt_puts(struct bt_fmt *f, const char *s)
{
	while (*s)
		fmt_putc(f, *s++);
}

static void fmt_hex(struct bt_fmt *f, uintptr_t v, int prefix0x_when_zero)
{
	static const char hex[] = "0123456789abcdef";
	char tmp[sizeof(uintptr_t) * 2];
	size_t n = 0;

	if (v == 0) {
		if (prefix0x_when_zero)
			fmt_puts(f, "0x");
		fmt_putc(f, '0');
		return;
	}
	fmt_puts(f, "0x");
	while (v) {
		tmp[n++] = hex[v & 0xf];
		v >>= 4;
	}
	while (n--)
		fmt_putc(f, tmp[n]);
}

static void fmt_offset(struct bt_fmt *f, uintptr_t addr, uintptr_t base)
{
	if (addr >= base) {
		fmt_putc(f, '+');
		fmt_hex(f, addr - base, 0);
	} else {
		fmt_putc(f, '-');
		fmt_hex(f, base - addr, 0);
	}
}

static size_t format_bt_line(char *buf, size_t cap, const void *addr_ptr,
                             const Dl_info *info, int append_nl)
{
	struct bt_fmt f = { buf, cap, 0 };
	uintptr_t addr = (uintptr_t)addr_ptr;

	if (info && info->dli_fname && info->dli_fname[0]) {
		fmt_puts(&f, info->dli_fname);
		fmt_putc(&f, '(');
		if (info->dli_sname) {
			fmt_puts(&f, info->dli_sname);
			fmt_offset(&f, addr, (uintptr_t)info->dli_saddr);
		} else if (info->dli_fbase) {
			fmt_offset(&f, addr, (uintptr_t)info->dli_fbase);
		}
		fmt_puts(&f, ") [");
		fmt_hex(&f, addr, 1);
		fmt_putc(&f, ']');
	} else {
		fmt_putc(&f, '[');
		fmt_hex(&f, addr, 1);
		fmt_putc(&f, ']');
	}

	if (append_nl)
		fmt_putc(&f, '\n');

	if (f.buf && f.cap > 0) {
		size_t nul = f.pos < f.cap ? f.pos : f.cap - 1;
		f.buf[nul] = '\0';
	}
	return f.pos;
}

char **__backtrace_symbols(void *const *array, int size)
{
	if (size < 0)
		return 0;
	if (size == 0)
		return malloc(0);
	if (!array)
		return 0;

	size_t n = (size_t)size;
	if (n > (size_t)-1 / sizeof(char *))
		return 0;
	size_t hdr_bytes = n * sizeof(char *);
	size_t total_str = 0;

	for (size_t i = 0; i < n; i++) {
		Dl_info info = {0};
		int ok = dladdr(array[i], &info);
		size_t len = format_bt_line(0, 0, array[i], ok ? &info : 0, 0) + 1;
		if (total_str > (size_t)-1 - hdr_bytes - len)
			return 0;
		total_str += len;
	}

	char **res = malloc(hdr_bytes + total_str);
	if (!res)
		return 0;

	char *p = (char *)res + hdr_bytes;
	size_t rem = total_str;
	for (size_t i = 0; i < n; i++) {
		Dl_info info = {0};
		int ok = dladdr(array[i], &info);
		size_t len = format_bt_line(p, rem, array[i], ok ? &info : 0, 0) + 1;
		res[i] = p;
		p += len;
		rem -= len;
	}
	return res;
}

static int write_all(int fd, const char *buf, size_t len)
{
	while (len > 0) {
		long r = __syscall(SYS_write, fd, buf, len);
		if (r == -EINTR)
			continue;
		if (r <= 0)
			return -1;
		buf += r;
		len -= (size_t)r;
	}
	return 0;
}

/*
 * Async-signal-safe crash-handler entry point: formats into a stack buffer and
 * emits directly via SYS_write without touching malloc or stdio locks.
 */
void __backtrace_symbols_fd(void *const *array, int size, int fd)
{
	if (size <= 0 || fd < 0 || !array)
		return;

	for (int i = 0; i < size; i++) {
		Dl_info info = {0};
		int ok = dladdr(array[i], &info);
		char buf[512];
		size_t len = format_bt_line(buf, sizeof(buf), array[i], ok ? &info : 0, 1);
		if (len >= sizeof(buf)) {
			buf[sizeof(buf) - 2] = '\n';
			len = sizeof(buf) - 1;
		}
		if (write_all(fd, buf, len) < 0)
			return;
	}
}

weak_alias(__backtrace, backtrace);
weak_alias(__backtrace_symbols, backtrace_symbols);
weak_alias(__backtrace_symbols_fd, backtrace_symbols_fd);
