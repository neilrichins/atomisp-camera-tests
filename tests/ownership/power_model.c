/* SPDX-License-Identifier: GPL-2.0-only */
#include "power_model.h"

#ifdef __KERNEL__
#include <linux/errno.h>
#else
#include <errno.h>
#endif

static int read_csi(struct atomisp_power_model *model, atomisp_reg_t *value)
{
	int result = model->ops->read_csi(model->context, value);

	if (result)
		return result;
	return *value == (atomisp_reg_t)~0U ? -ENODEV : 0;
}

static int update_port_bits(struct atomisp_power_model *model, atomisp_reg_t csi_value,
			    atomisp_reg_t port_bits)
{
	atomisp_reg_t desired = (csi_value & ~ATOMISP_CSI_PORT_DISABLE_MASK) | port_bits;
	atomisp_reg_t observed;
	int result;

	if (csi_value == desired)
		return 0;
	result = model->ops->write_csi(model->context, desired);
	if (result)
		return result;
	result = read_csi(model, &observed);
	if (result)
		return result;
	return (observed & ATOMISP_CSI_PORT_DISABLE_MASK) == port_bits ? 0 : -EIO;
}

static int restore_port_bits(struct atomisp_power_model *model)
{
	atomisp_reg_t csi_value;
	int result = read_csi(model, &csi_value);

	if (result)
		return result;
	return update_port_bits(model, csi_value, model->saved_port_bits);
}

static int power_on_and_identify(struct atomisp_power_model *model)
{
	int result = model->ops->set_power(model->context, true);

	if (result)
		return result;
	return model->ops->check_identity(model->context);
}

int atomisp_attach_child(struct atomisp_power_model *model)
{
	if (model->child_attached ||
	    (model->state != ATOMISP_COLD && model->state != ATOMISP_SUSPENDED))
		return -EBUSY;
	model->child_attached = true;
	return 0;
}

int atomisp_detach_child(struct atomisp_power_model *model)
{
	int result = 0;

	if (!model->child_attached)
		return -ENODEV;
	if (model->state == ATOMISP_ACTIVE) {
		result = atomisp_suspend(model);
		if (result)
			model->state = ATOMISP_FAULT;
	}
	model->child_attached = false;
	return result;
}

int atomisp_handoff_out(struct atomisp_power_model *model,
			struct atomisp_power_handoff *saved)
{
	if (model->child_attached || model->state == ATOMISP_ACTIVE)
		return -EBUSY;
	*saved = (struct atomisp_power_handoff) {
		.state = model->state,
		.saved_port_bits = model->saved_port_bits,
	};
	model->state = ATOMISP_FAULT;
	return 0;
}

int atomisp_handoff_in(struct atomisp_power_model *model,
		       const struct atomisp_power_handoff *saved)
{
	if (model->child_attached || model->state != ATOMISP_COLD)
		return -EBUSY;
	if (saved->state != ATOMISP_SUSPENDED)
		return -EIO;
	if (saved->saved_port_bits & ~ATOMISP_CSI_PORT_DISABLE_MASK)
		return -EINVAL;
	model->saved_port_bits = saved->saved_port_bits;
	model->state = ATOMISP_SUSPENDED;
	return 0;
}

int atomisp_start(struct atomisp_power_model *model)
{
	atomisp_reg_t csi_value;
	int result;

	if (!model->child_attached || model->state != ATOMISP_COLD)
		return -EBUSY;
	result = power_on_and_identify(model);
	if (!result)
		result = read_csi(model, &csi_value);
	/* No saved configuration exists on the first start. */
	model->state = result ? ATOMISP_FAULT : ATOMISP_ACTIVE;
	return result;
}

int atomisp_suspend(struct atomisp_power_model *model)
{
	atomisp_reg_t csi_value;
	int result, rollback;

	if (!model->child_attached || model->state != ATOMISP_ACTIVE)
		return -EBUSY;
	result = read_csi(model, &csi_value);
	if (result)
		return result;
	model->saved_port_bits = csi_value & ATOMISP_CSI_PORT_DISABLE_MASK;

	result = update_port_bits(model, csi_value, ATOMISP_CSI_PORT_DISABLE_MASK);
	if (result) {
		/* Even a failed write may have changed the register. Power is still on. */
		rollback = restore_port_bits(model);
		if (rollback) {
			model->state = ATOMISP_FAULT;
			return rollback;
		}
		return result;
	}

	result = model->ops->set_power(model->context, false);
	/* A failed power request leaves configuration access uncertain. */
	model->state = result ? ATOMISP_FAULT : ATOMISP_SUSPENDED;
	return result;
}

int atomisp_resume(struct atomisp_power_model *model)
{
	int result;

	if (!model->child_attached || model->state != ATOMISP_SUSPENDED)
		return -EBUSY;
	result = power_on_and_identify(model);
	if (!result)
		result = restore_port_bits(model);
	/* A failed restore leaves the device unavailable for capture. */
	model->state = result ? ATOMISP_FAULT : ATOMISP_ACTIVE;
	return result;
}
