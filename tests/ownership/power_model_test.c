/* SPDX-License-Identifier: GPL-2.0-only */
#include "power_model.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

struct fake_device {
	uint32_t csi;
	bool powered;
	unsigned int reads, writes, power_requests;
	unsigned int fail_read, fail_write, ignore_write;
	bool fail_power, lose_context, wrong_identity;
	char trace[32];
	size_t trace_length;
};

static void record(struct fake_device *device, char operation)
{
	assert(device->trace_length < sizeof(device->trace) - 1);
	device->trace[device->trace_length++] = operation;
}

static int fake_read(void *context, uint32_t *value)
{
	struct fake_device *device = context;

	assert(device->powered);
	record(device, 'r');
	if (++device->reads == device->fail_read)
		return -EIO;
	*value = device->csi;
	return 0;
}

static int fake_identify(void *context)
{
	struct fake_device *device = context;

	assert(device->powered);
	record(device, 'i');
	return device->wrong_identity ? -ENODEV : 0;
}

static int fake_write(void *context, uint32_t value)
{
	struct fake_device *device = context;

	assert(device->powered);
	record(device, 'w');
	if (++device->writes != device->ignore_write)
		device->csi = value;
	return device->writes == device->fail_write ? -EIO : 0;
}

static int fake_power(void *context, bool on)
{
	struct fake_device *device = context;

	assert(device->powered != on);
	if (!on)
		assert((device->csi & ATOMISP_CSI_PORT_DISABLE_MASK) ==
		       ATOMISP_CSI_PORT_DISABLE_MASK);
	record(device, on ? '+' : '-');
	device->power_requests++;
	/* Model a request that takes effect even when acknowledgement fails. */
	device->powered = on;
	if (on && device->lose_context)
		device->csi = 0x3f8;
	return device->fail_power ? -ETIMEDOUT : 0;
}

static const struct atomisp_power_ops fake_ops = {
	.check_identity = fake_identify,
	.read_csi = fake_read,
	.write_csi = fake_write,
	.set_power = fake_power,
};

static struct atomisp_power_model active_model(struct fake_device *device)
{
	return (struct atomisp_power_model) {
		.ops = &fake_ops,
		.context = device,
		.state = ATOMISP_ACTIVE,
		.child_attached = true,
	};
}

static void round_trip(bool lose_context)
{
	struct fake_device device = {
		.csi = 0x1fa,
		.powered = true,
		.lose_context = lose_context,
	};
	struct atomisp_power_model model = active_model(&device);

	assert(atomisp_suspend(&model) == 0);
	assert(model.state == ATOMISP_SUSPENDED);
	assert(atomisp_suspend(&model) == -EBUSY);
	assert(atomisp_resume(&model) == 0);
	assert(model.state == ATOMISP_ACTIVE);
	assert(device.csi == (lose_context ? 0x3fa : 0x1fa));
	assert(strcmp(device.trace, "rwr-+irwr") == 0);
}

static void rejected_initial_read(void)
{
	struct fake_device device = { .csi = UINT32_MAX, .powered = true };
	struct atomisp_power_model model = active_model(&device);

	assert(atomisp_resume(&model) == -EBUSY);
	assert(atomisp_suspend(&model) == -ENODEV);
	assert(model.state == ATOMISP_ACTIVE);
	assert(strcmp(device.trace, "r") == 0);
}

static void failed_port_change(unsigned int fail_write, unsigned int fail_read,
			       unsigned int ignore_write)
{
	struct fake_device device = {
		.csi = 0x3f8,
		.powered = true,
		.fail_write = fail_write,
		.fail_read = fail_read,
		.ignore_write = ignore_write,
	};
	struct atomisp_power_model model = active_model(&device);

	assert(atomisp_suspend(&model) == -EIO);
	assert(model.state == ATOMISP_ACTIVE);
	assert(device.csi == 0x3f8);
	assert(device.power_requests == 0);
}

static void failed_rollback(void)
{
	struct fake_device device = {
		.csi = 0x3f8,
		.powered = true,
		.fail_write = 1,
		.fail_read = 2,
	};
	struct atomisp_power_model model = active_model(&device);

	assert(atomisp_suspend(&model) == -EIO);
	assert(model.state == ATOMISP_FAULT);
	assert(atomisp_resume(&model) == -EBUSY);
	assert(device.power_requests == 0);
	assert(strcmp(device.trace, "rwr") == 0);
}

static void unacknowledged_transition(bool fail_resume)
{
	struct fake_device device = { .csi = 0x3f8, .powered = true };
	struct atomisp_power_model model = active_model(&device);

	if (fail_resume) {
		assert(atomisp_suspend(&model) == 0);
		device.fail_power = true;
		assert(atomisp_resume(&model) == -ETIMEDOUT);
		assert(strcmp(device.trace, "rwr-+") == 0);
	} else {
		device.fail_power = true;
		assert(atomisp_suspend(&model) == -ETIMEDOUT);
		assert(strcmp(device.trace, "rwr-") == 0);
	}
	assert(model.state == ATOMISP_FAULT);
	assert(atomisp_suspend(&model) == -EBUSY);
	assert(atomisp_resume(&model) == -EBUSY);
}

static void failed_resume_restore(void)
{
	struct fake_device device = {
		.csi = 0x3f8,
		.powered = true,
		.ignore_write = 2,
	};
	struct atomisp_power_model model = active_model(&device);

	assert(atomisp_suspend(&model) == 0);
	assert(atomisp_resume(&model) == -EIO);
	assert(model.state == ATOMISP_FAULT);
	assert(device.powered);
	assert(strcmp(device.trace, "rwr-+irwr") == 0);
}

static void cold_start(void)
{
	struct fake_device device = { .csi = 0x3f9 };
	struct atomisp_power_model model = active_model(&device);

	model.state = ATOMISP_COLD;
	assert(atomisp_suspend(&model) == -EBUSY);
	assert(atomisp_resume(&model) == -EBUSY);
	assert(atomisp_start(&model) == 0);
	assert(atomisp_start(&model) == -EBUSY);
	assert(model.state == ATOMISP_ACTIVE);
	assert(device.csi == 0x3f9);
	assert(device.writes == 0);
	assert(strcmp(device.trace, "+ir") == 0);
	assert(atomisp_suspend(&model) == 0);
	assert(atomisp_resume(&model) == 0);
	assert(device.csi == 0x3f9);
}

static void rejected_start(bool power_fails, bool wrong_identity, int expected)
{
	struct fake_device device = {
		.csi = UINT32_MAX,
		.fail_power = power_fails,
		.wrong_identity = wrong_identity,
	};
	struct atomisp_power_model model = active_model(&device);

	model.state = ATOMISP_COLD;
	assert(atomisp_start(&model) == expected);
	assert(model.state == ATOMISP_FAULT);
	assert(atomisp_start(&model) == -EBUSY);
	assert(atomisp_suspend(&model) == -EBUSY);
	assert(device.power_requests == 1);
	assert(device.writes == 0);
	assert(strcmp(device.trace, power_fails ? "+" : wrong_identity ? "+i" : "+ir") == 0);
}

static void changed_resume_identity(void)
{
	struct fake_device device = { .csi = 0x3f8, .powered = true };
	struct atomisp_power_model model = active_model(&device);

	assert(atomisp_suspend(&model) == 0);
	device.wrong_identity = true;
	assert(atomisp_resume(&model) == -ENODEV);
	assert(model.state == ATOMISP_FAULT);
	assert(strcmp(device.trace, "rwr-+i") == 0);
}

static void detach_and_rebind(bool already_suspended)
{
	struct fake_device device = {
		.csi = 0x3fa,
		.powered = true,
		.lose_context = true,
	};
	struct atomisp_power_model model = active_model(&device);

	assert(atomisp_attach_child(&model) == -EBUSY);
	if (already_suspended)
		assert(atomisp_suspend(&model) == 0);
	assert(atomisp_detach_child(&model) == 0);
	assert(!model.child_attached);
	assert(model.state == ATOMISP_SUSPENDED);
	assert(model.saved_port_bits == 2);
	assert(atomisp_detach_child(&model) == -ENODEV);
	assert(atomisp_resume(&model) == -EBUSY);
	assert(strcmp(device.trace, "rwr-") == 0);
	assert(atomisp_attach_child(&model) == 0);
	assert(atomisp_resume(&model) == 0);
	assert(device.csi == 0x3fa);
	assert(strcmp(device.trace, "rwr-+irwr") == 0);
}

static void detach_with_power_timeout(bool previously_faulted)
{
	struct fake_device device = { .csi = 0x3fa, .powered = true, .fail_power = true };
	struct atomisp_power_model model = active_model(&device);

	if (previously_faulted)
		assert(atomisp_suspend(&model) == -ETIMEDOUT);
	assert(atomisp_detach_child(&model) == (previously_faulted ? 0 : -ETIMEDOUT));
	assert(!model.child_attached);
	assert(model.state == ATOMISP_FAULT);
	assert(model.saved_port_bits == 2);
	assert(atomisp_attach_child(&model) == -EBUSY);
	assert(atomisp_start(&model) == -EBUSY);
	assert(atomisp_suspend(&model) == -EBUSY);
	assert(atomisp_resume(&model) == -EBUSY);
	assert(strcmp(device.trace, "rwr-") == 0);
}

static void detach_without_start(void)
{
	struct fake_device device = { 0 };
	struct atomisp_power_model model = active_model(&device);

	model.state = ATOMISP_COLD;
	assert(atomisp_detach_child(&model) == 0);
	assert(!model.child_attached);
	assert(atomisp_start(&model) == -EBUSY);
	assert(atomisp_attach_child(&model) == 0);
	assert(device.trace_length == 0);
}

static void release_unused(void)
{
	struct fake_device device = { 0 };
	struct atomisp_power_model model = active_model(&device);
	struct atomisp_power_handoff saved;

	model.state = ATOMISP_COLD;
	assert(atomisp_handoff_out(&model, &saved) == -EBUSY);
	assert(atomisp_detach_child(&model) == 0);
	assert(atomisp_handoff_out(&model, &saved) == 0);
	assert(saved.state == ATOMISP_COLD);
	assert(device.trace_length == 0);
}

static void release_after_start(bool power_fails)
{
	struct fake_device device = {
		.csi = 0x3fa,
		.powered = true,
		.fail_power = power_fails,
	};
	struct atomisp_power_model model = active_model(&device);
	struct atomisp_power_model replacement = active_model(&device);
	struct atomisp_power_handoff saved;

	replacement.state = ATOMISP_COLD;
	replacement.child_attached = false;
	assert(atomisp_handoff_out(&model, &saved) == -EBUSY);
	assert(atomisp_detach_child(&model) == (power_fails ? -ETIMEDOUT : 0));
	assert(!device.powered);
	assert(atomisp_handoff_out(&model, &saved) == 0);
	assert(model.state == ATOMISP_FAULT);
	assert(saved.saved_port_bits == 2);
	assert(atomisp_attach_child(&model) == -EBUSY);
	assert(atomisp_resume(&model) == -EBUSY);
	assert(strcmp(device.trace, "rwr-") == 0);

	if (power_fails) {
		assert(saved.state == ATOMISP_FAULT);
		assert(atomisp_handoff_in(&replacement, &saved) == -EIO);
		assert(strcmp(device.trace, "rwr-") == 0);
	} else {
		assert(saved.state == ATOMISP_SUSPENDED);
		assert(atomisp_handoff_in(&replacement, &saved) == 0);
		assert(atomisp_handoff_in(&replacement, &saved) == -EBUSY);
		assert(atomisp_attach_child(&replacement) == 0);
		assert(atomisp_resume(&replacement) == 0);
		assert(device.csi == 0x3fa);
		assert(strcmp(device.trace, "rwr-+irwr") == 0);
	}
}

int main(void)
{
	round_trip(false);
	round_trip(true);
	rejected_initial_read();
	failed_port_change(1, 0, 0);
	failed_port_change(0, 2, 0);
	failed_port_change(0, 0, 1);
	failed_rollback();
	unacknowledged_transition(false);
	unacknowledged_transition(true);
	failed_resume_restore();
	cold_start();
	rejected_start(true, false, -ETIMEDOUT);
	rejected_start(false, true, -ENODEV);
	rejected_start(false, false, -ENODEV);
	changed_resume_identity();
	detach_and_rebind(false);
	detach_and_rebind(true);
	detach_with_power_timeout(false);
	detach_with_power_timeout(true);
	detach_without_start();
	release_unused();
	release_after_start(false);
	release_after_start(true);
	puts("23 offline AtomISP power-sequencing cases passed");
	return 0;
}
