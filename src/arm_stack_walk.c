/*
 * Copyright (C) 2025 Synaptics Incorporated
 * Author: Jisheng Zhang <jszhang@kernel.org>
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Return addresses for the crash report. The decoder of the unwind instructions is from Zephyr 4.4.2,
 * arch/arm/core/stacktrace.c. The SDK has its own copy for two reasons: Zephyr before 4.4 has none
 * (nRF Connect SDK 3.3), and the walk of Zephyr loses the callers of a function that ends with a call
 * that does not return, for example a failed assertion.
 */

#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/linker-defs.h>

#include "diagnostics.h"

#define EXIDX_CANTUNWIND	0x1
#define EHABI_ENTRY_MASK	0xff000000
#define EHABI_ENTRY_SU16	0x80000000
#define EHABI_ENTRY_LU16	0x81000000

struct unwind_control_block {
	uint32_t vrs[16];
	const uint32_t *insn;
	int total;
	int byte;
};

struct unwind_index {
	uint32_t offset;
	uint32_t insn;
};

extern const struct unwind_index __exidx_start[];
extern const struct unwind_index __exidx_end[];

static ALWAYS_INLINE uint32_t prel31_to_addr(const uint32_t *prel31)
{
	int offset = (((int)(*prel31)) << 1) >> 1;

	return (uint32_t)prel31 + offset;
}

static const struct unwind_index *unwind_find_index(const struct unwind_index *start,
						    const struct unwind_index *end,
						    uint32_t pc)
{
	const struct unwind_index *mid;

	while (start < end - 1) {
		mid = start + ((end - start + 1) / 2);
		if (pc < prel31_to_addr(&mid->offset)) {
			end = mid;
		} else {
			start = mid;
		}
	}

	return start;
}

static uint8_t unwind_exec_get_next(struct unwind_control_block *ucb)
{
	uint8_t insn;

	insn = ((*ucb->insn) >> (ucb->byte * 8)) & 0xff;

	if (ucb->byte == 0) {
		++ucb->insn;
		ucb->byte = 3;
	} else {
		--ucb->byte;
	}
	--ucb->total;

	return insn;
}

typedef bool (*unwind_insn_fn)(struct unwind_control_block *ucb, uint8_t insn);
struct unwind_insn_entry {
	uint8_t insn_msk;
	uint8_t insn_val;
	unwind_insn_fn insn_fn;
};

/*
 * vsp = vsp + (xxxxxx << 2) + 4
 */
static bool insn_00xxxxxx(struct unwind_control_block *ucb, uint8_t insn)
{
	ucb->vrs[13] += ((insn & 0x3f) << 2) + 4;

	return true;
}

/*
 * vsp = vsp - (xxxxxx << 2) - 4
 */
static bool insn_01xxxxxx(struct unwind_control_block *ucb, uint8_t insn)
{
	ucb->vrs[13] -= ((insn & 0x3f) << 2) + 4;

	return true;
}

/*
 * 10000000_00000000: Refuse to unwind
 * 1000iiii_iiiiiiii(i not all 0): Pop {r15-r12}, {r11-r4}
 */
static bool insn_1000iiii_iiiiiiii(struct unwind_control_block *ucb, uint8_t insn)
{
	uint16_t mask = (insn & 0xf) << 8 | unwind_exec_get_next(ucb);
	uint32_t *vsp = (uint32_t *)ucb->vrs[13];
	bool pop_r13 = mask & (1 << (13 - 4));

	/* refuse to unwind */
	if (mask == 0) {
		return false;
	}

	for (uint8_t reg = 4; mask; mask >>= 1, ++reg) {
		if ((mask & 1)) {
			ucb->vrs[reg] = *vsp++;
		}
	}

	if (!pop_r13) {
		ucb->vrs[13] = (uint32_t)vsp;
	}

	return true;
}

/*
 * Reserved for arm register to register moves
 */
static bool insn_10011101(struct unwind_control_block *ucb, uint8_t insn)
{
	return true;
}

/*
 * Reserved for iwmmx register to register moves
 */
static bool insn_10011111(struct unwind_control_block *ucb, uint8_t insn)
{
	return true;
}

/*
 * vsp = r[nnnn]
 */
static bool insn_1001nnnn(struct unwind_control_block *ucb, uint8_t insn)
{
	/* rely on compiler to do the right thing and not have nnnn as 13/15 */
	ucb->vrs[13] = ucb->vrs[insn & 0xf];

	return true;
}

/*
 * Pop r4-r[4+nnn]
 */
static bool insn_10100nnn(struct unwind_control_block *ucb, uint8_t insn)
{
	uint32_t *vsp = (uint32_t *)ucb->vrs[13];

	for (uint8_t reg = 4; reg <= (insn & 0x7) + 4; ++reg) {
		ucb->vrs[reg] = *vsp++;
	}

	ucb->vrs[13] = (uint32_t)vsp;

	return true;
}

/*
 * Pop r4-r[4+nnn], r14
 */
static bool insn_10101nnn(struct unwind_control_block *ucb, uint8_t insn)
{
	uint32_t *vsp = (uint32_t *)ucb->vrs[13];

	for (uint8_t reg = 4; reg <= (insn & 0x7) + 4; ++reg) {
		ucb->vrs[reg] = *vsp++;
	}
	ucb->vrs[14] = *vsp++;

	ucb->vrs[13] = (uint32_t)vsp;

	return true;
}

/*
 * Finish
 */
static bool insn_10110000(struct unwind_control_block *ucb, uint8_t insn)
{
	ucb->total = 0;
	return true;
}

/*
 * Pop {r3, r2, r1, r0}
 */
static bool insn_10110001_0000iiii(struct unwind_control_block *ucb, uint8_t insn)
{
	uint32_t *vsp = (uint32_t *)ucb->vrs[13];
	uint8_t mask = unwind_exec_get_next(ucb);

	/* 10110001_00000000 or 10110001_xxxxyyyy, xxxx != 0000 */
	if (mask == 0 || (mask & 0xf0) != 0) {
		return false;
	}

	for (uint8_t reg = 0; mask; mask >>= 1, ++reg) {
		if ((mask & 1)) {
			ucb->vrs[reg] = *vsp++;
		}
	}

	ucb->vrs[13] = (uint32_t)vsp;

	return true;
}

/*
 * vsp = vsp + 0x204 + (uleb128 << 2), the number can have several bytes
 */
static bool insn_10110010_uleb128(struct unwind_control_block *ucb, uint8_t insn)
{
	uint32_t value = 0;
	uint8_t byte;
	int shift = 0;

	do {
		if (ucb->total <= 0 || shift > 28) {
			return false;
		}
		byte = unwind_exec_get_next(ucb);
		value |= (uint32_t)(byte & 0x7f) << shift;
		shift += 7;
	} while ((byte & 0x80) != 0);
	ucb->vrs[13] += 0x204 + (value << 2);

	return true;
}

/*
 * Pop VFP D[ssss]-D[ssss+cccc] saved by FSTMFDX
 */
static bool insn_10110011_sssscccc(struct unwind_control_block *ucb, uint8_t insn)
{
	uint32_t *vsp = (uint32_t *)ucb->vrs[13];

	/* VFP registers are ignored */
	vsp += 2 * ((unwind_exec_get_next(ucb) & 0xf) + 1) + 1;

	ucb->vrs[13] = (uint32_t)vsp;

	return true;
}

/*
 * Pop VFP D[8]-D[8+nnn] saved by FSTMFDX
 */
static bool insn_10111nnn(struct unwind_control_block *ucb, uint8_t insn)
{
	uint32_t *vsp = (uint32_t *)ucb->vrs[13];

	vsp += 2 * ((insn & 0x7) + 1) + 1;

	ucb->vrs[13] = (uint32_t)vsp;

	return true;
}

/*
 * Pop VFP D[16+ssss]-D[16+ssss+cccc] saved by VPUSH
 */
static bool insn_11001000_sssscccc(struct unwind_control_block *ucb, uint8_t insn)
{
	uint32_t *vsp = (uint32_t *)ucb->vrs[13];

	vsp += 2 * ((unwind_exec_get_next(ucb) & 0xf) + 1);

	ucb->vrs[13] = (uint32_t)vsp;

	return true;
}

/*
 * Pop VFP D[ssss]-D[ssss+cccc] saved by VPUSH
 */
static bool insn_11001001_sssscccc(struct unwind_control_block *ucb, uint8_t insn)
{
	uint32_t *vsp = (uint32_t *)ucb->vrs[13];

	vsp += 2 * ((unwind_exec_get_next(ucb) & 0xf) + 1);

	ucb->vrs[13] = (uint32_t)vsp;

	return true;
}

/*
 * Pop VFP D[8]-D[8+nnn] saved by VPUSH
 */
static bool insn_11010nnn(struct unwind_control_block *ucb, uint8_t insn)
{
	uint32_t *vsp = (uint32_t *)ucb->vrs[13];

	vsp += 2 * ((insn & 0x7) + 1);

	ucb->vrs[13] = (uint32_t)vsp;

	return true;
}

static const struct unwind_insn_entry unwind_insns[] = {
	{
		.insn_msk = 0xc0,
		.insn_val = 0x00,
		.insn_fn = insn_00xxxxxx,
	},
	{
		.insn_msk = 0xc0,
		.insn_val = 0x40,
		.insn_fn = insn_01xxxxxx,
	},
	{
		.insn_msk = 0xf0,
		.insn_val = 0x80,
		.insn_fn = insn_1000iiii_iiiiiiii,
	},
	{
		.insn_msk = 0xff,
		.insn_val = 0x9d,
		.insn_fn = insn_10011101,
	},
	{
		.insn_msk = 0xff,
		.insn_val = 0x9f,
		.insn_fn = insn_10011111,
	},
	{
		.insn_msk = 0xf0,
		.insn_val = 0x90,
		.insn_fn = insn_1001nnnn,
	},
	{
		.insn_msk = 0xf8,
		.insn_val = 0xa0,
		.insn_fn = insn_10100nnn,
	},
	{
		.insn_msk = 0xf8,
		.insn_val = 0xa8,
		.insn_fn = insn_10101nnn,
	},
	{
		.insn_msk = 0xff,
		.insn_val = 0xb0,
		.insn_fn = insn_10110000,
	},
	{
		.insn_msk = 0xff,
		.insn_val = 0xb1,
		.insn_fn = insn_10110001_0000iiii,
	},
	{
		.insn_msk = 0xff,
		.insn_val = 0xb2,
		.insn_fn = insn_10110010_uleb128,
	},
	{
		.insn_msk = 0xff,
		.insn_val = 0xb3,
		.insn_fn = insn_10110011_sssscccc,
	},
	{
		.insn_msk = 0xf8,
		.insn_val = 0xb8,
		.insn_fn = insn_10111nnn,
	},
	{
		.insn_msk = 0xff,
		.insn_val = 0xc8,
		.insn_fn = insn_11001000_sssscccc,
	},
	{
		.insn_msk = 0xff,
		.insn_val = 0xc9,
		.insn_fn = insn_11001001_sssscccc,
	},
	{
		.insn_msk = 0xf8,
		.insn_val = 0xd0,
		.insn_fn = insn_11010nnn,
	},
};

static bool unwind_exec_insn(struct unwind_control_block *ucb)
{
	int i;
	uint8_t insn = unwind_exec_get_next(ucb);

	for (i = 0; i < (sizeof(unwind_insns) / sizeof((unwind_insns)[0])); i++) {
		if ((insn & unwind_insns[i].insn_msk) == unwind_insns[i].insn_val) {
			if (!unwind_insns[i].insn_fn(ucb, insn)) {
				return false;
			}
			break;
		}
	}

	if (i == (sizeof(unwind_insns) / sizeof((unwind_insns)[0]))) {
		return false;
	}

	return true;
}

static bool unwind_one_frame(struct unwind_control_block *ucb, uint32_t lookup)
{
	const struct unwind_index *index;
	const uint32_t *insn;

	index = unwind_find_index(__exidx_start, __exidx_end, lookup);
	if (index->insn == EXIDX_CANTUNWIND) {
		return false;
	}

	if (index->insn & (1 << 31)) {
		insn = &index->insn;
	} else {
		insn = (uint32_t *)prel31_to_addr(&index->insn);
	}

	ucb->insn = insn;

	if ((*insn & EHABI_ENTRY_MASK) == EHABI_ENTRY_SU16) {
		ucb->total = 3;
		ucb->byte = 2;
	} else if ((*insn & EHABI_ENTRY_MASK) == EHABI_ENTRY_LU16) {
		ucb->total = 4 * ((*insn >> 16) & 0xff) + 2;
		ucb->byte = 1;
	} else {
		return false;
	}

	ucb->vrs[15] = 0;
	while (ucb->total > 0) {
		if (!unwind_exec_insn(ucb)) {
			return false;
		}
	}

	/* if unwind_exec_insn() didn't update PC, load LR */
	if (ucb->vrs[15] == 0) {
		ucb->vrs[15] = ucb->vrs[14];
	}

	return true;
}

/* The largest unwind instruction reads 33 words. */
static bool stack_ok(uint32_t sp)
{
	uint32_t start = DT_REG_ADDR(DT_CHOSEN(zephyr_sram));
	uint32_t size = DT_REG_SIZE(DT_CHOSEN(zephyr_sram));

	return (sp & 3U) == 0 && sp >= start && sp - start <= size - 33U * sizeof(uint32_t);
}

void diag_stack_walk(const struct diag_walk_start *from, diag_walk_cb cb, void *cookie)
{
	struct unwind_control_block ucb = {};
	bool is_return = from->is_return;

	memcpy(&ucb.vrs[4], from->r4_r11, sizeof(from->r4_r11));
	ucb.vrs[13] = from->sp;
	ucb.vrs[14] = from->lr;
	ucb.vrs[15] = from->pc;
	/* The callback ends the walk after DIAG_TRACE_MAX addresses at the latest. */
	while (cb(cookie, ucb.vrs[15])) {
		/* A return address can be the start of the next function, if the call was the last
		 * instruction. The call itself is always in the right one.
		 */
		uint32_t lookup = (ucb.vrs[15] & ~1U) - (is_return ? 2U : 0U);

		if (!stack_ok(ucb.vrs[13]) || !unwind_one_frame(&ucb, lookup)) {
			break;
		}
		is_return = true;
	}
}
