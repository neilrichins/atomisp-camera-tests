/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ATOMISP_WINDOW_PROBE_H
#define ATOMISP_WINDOW_PROBE_H

#include "power_model.h"

#define ATOMISP_PROBE_COMMAND 0x04
#define ATOMISP_PROBE_BAR 0x10
#define ATOMISP_PROBE_COMMAND_MASK 0xffffU
#define ATOMISP_PROBE_MEMORY 0x2U
#define ATOMISP_PROBE_MASTER 0x4U

struct atomisp_window_ops {
	int (*read_config)(void *context, unsigned int offset, atomisp_reg_t *value);
	int (*write_config)(void *context, unsigned int offset, atomisp_reg_t value);
	int (*read_status)(void *context, atomisp_reg_t *value);
};

int atomisp_window_access_check(atomisp_reg_t control);
int atomisp_probe_window(const struct atomisp_window_ops *ops, void *context,
			 atomisp_reg_t base, atomisp_reg_t *status, bool *restore_failed);

struct atomisp_mmu_base_ops {
	atomisp_reg_t (*read)(void *context, unsigned int unit);
	void (*write)(void *context, unsigned int unit, atomisp_reg_t value);
	int (*check)(void *context, bool *retain_bases);
};

int atomisp_probe_mmu_bases(const struct atomisp_mmu_base_ops *ops, void *context,
			   atomisp_reg_t page_number, bool *restore_failed);

#endif
