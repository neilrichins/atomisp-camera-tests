/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ATOMISP_POWER_MODEL_H
#define ATOMISP_POWER_MODEL_H

#ifdef __KERNEL__
#include <linux/types.h>
typedef u32 atomisp_reg_t;
#else
#include <stdbool.h>
#include <stdint.h>
typedef uint32_t atomisp_reg_t;
#endif

#define ATOMISP_CSI_PORT_DISABLE_MASK 0x7U

enum atomisp_power_state {
	ATOMISP_COLD,
	ATOMISP_ACTIVE,
	ATOMISP_SUSPENDED,
	ATOMISP_FAULT,
};

struct atomisp_power_ops {
	int (*check_identity)(void *context);
	int (*read_csi)(void *context, atomisp_reg_t *value);
	int (*write_csi)(void *context, atomisp_reg_t value);
	/* Return zero only after the requested power state is acknowledged. */
	int (*set_power)(void *context, bool on);
};

struct atomisp_power_model {
	const struct atomisp_power_ops *ops;
	void *context;
	enum atomisp_power_state state;
	atomisp_reg_t saved_port_bits;
	bool child_attached;
};

struct atomisp_power_handoff {
	enum atomisp_power_state state;
	atomisp_reg_t saved_port_bits;
};

int atomisp_attach_child(struct atomisp_power_model *model);
int atomisp_detach_child(struct atomisp_power_model *model);
int atomisp_handoff_out(struct atomisp_power_model *model,
			struct atomisp_power_handoff *saved);
int atomisp_handoff_in(struct atomisp_power_model *model,
		       const struct atomisp_power_handoff *saved);
int atomisp_start(struct atomisp_power_model *model);
int atomisp_suspend(struct atomisp_power_model *model);
int atomisp_resume(struct atomisp_power_model *model);

#endif
