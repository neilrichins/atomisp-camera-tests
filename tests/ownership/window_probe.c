/* SPDX-License-Identifier: GPL-2.0-only */
#include "window_probe.h"

#ifdef __KERNEL__
#include <linux/errno.h>
#else
#include <errno.h>
#endif

int atomisp_window_access_check(atomisp_reg_t control)
{
	if (control == ~0U)
		return -ENODATA;
	/* Bit 31 blocks primary configuration cycles. The mailbox is sideband. */
	if (control & (1U << 30))
		return -EACCES;
	return 0;
}

static int write_verify(const struct atomisp_window_ops *ops, void *context,
			unsigned int reg, atomisp_reg_t value, atomisp_reg_t mask)
{
	atomisp_reg_t observed;
	int ret;

	ret = ops->write_config(context, reg, value);
	if (ret)
		return ret;
	ret = ops->read_config(context, reg, &observed);
	if (ret)
		return ret;
	return (observed & mask) == value ? 0 : -EIO;
}

int atomisp_probe_window(const struct atomisp_window_ops *ops, void *context,
			 atomisp_reg_t base, atomisp_reg_t *status, bool *restore_failed)
{
	atomisp_reg_t command, original_bar;
	int ret, restore;

	*restore_failed = false;
	if (!base || (base & 0x3fffffU))
		return -EINVAL;
	ret = ops->read_config(context, ATOMISP_PROBE_COMMAND, &command);
	if (ret)
		return ret;
	command &= ATOMISP_PROBE_COMMAND_MASK;
	if (command & (ATOMISP_PROBE_MEMORY | ATOMISP_PROBE_MASTER))
		return -EBUSY;
	ret = ops->read_config(context, ATOMISP_PROBE_BAR, &original_bar);
	if (ret)
		return ret;
	if (original_bar)
		return -EBUSY;

	ret = write_verify(ops, context, ATOMISP_PROBE_BAR, base, ~0U);
	if (!ret) {
		/* Zero the adjacent write-one-to-clear PCI Status bits. */
		ret = write_verify(ops, context, ATOMISP_PROBE_COMMAND,
				   command | ATOMISP_PROBE_MEMORY, ATOMISP_PROBE_COMMAND_MASK);
		if (!ret)
			ret = ops->read_status(context, status);
		/* Disable decode before changing the address. */
		restore = write_verify(ops, context, ATOMISP_PROBE_COMMAND,
				       command, ATOMISP_PROBE_COMMAND_MASK);
		if (restore)
			goto fault;
	}

	restore = write_verify(ops, context, ATOMISP_PROBE_BAR, original_bar, ~0U);
	if (restore)
		goto fault;
	return ret;

fault:
	*restore_failed = true;
	return restore;
}

int atomisp_probe_mmu_bases(const struct atomisp_mmu_base_ops *ops, void *context,
			   atomisp_reg_t page_number, bool *restore_failed)
{
	int ret = 0;

	*restore_failed = false;
	if (!page_number || page_number > 0xffffffU)
		return -EINVAL;
	if (ops->read(context, 0) || ops->read(context, 1))
		return -EBUSY;

	ops->write(context, 0, page_number);
	/* Read back the write and verify that it left the other base untouched. */
	if (ops->read(context, 0) != page_number || ops->read(context, 1)) {
		ret = -EIO;
	} else {
		ops->write(context, 1, page_number);
		if (ops->read(context, 1) != page_number || ops->read(context, 0) != page_number)
			ret = -EIO;
		else if (ops->check) {
			ret = ops->check(context, restore_failed);
			/* A client that cannot quiesce hardware must keep its mapping. */
			if (*restore_failed)
				return ret ? ret : -EIO;
		}
	}

	/* Even a rejected write may have taken effect. Restore both bases. */
	ops->write(context, 1, 0);
	ops->write(context, 0, 0);
	*restore_failed = (ops->read(context, 1) | ops->read(context, 0)) != 0;
	return *restore_failed ? -EIO : ret;
}
