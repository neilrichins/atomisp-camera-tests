/* SPDX-License-Identifier: GPL-2.0-only */
#include "window_probe.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define TRIAL_BASE 0x90000000U

struct fixture {
	atomisp_reg_t command, address;
	unsigned int writes, fail_write;
	bool discard_enable, fail_read;
	char trace[16];
	size_t length;
};

static void record(struct fixture *f, char operation)
{
	assert(f->length < sizeof(f->trace) - 1);
	f->trace[f->length++] = operation;
}

static int read_config(void *context, unsigned int reg, atomisp_reg_t *value)
{
	struct fixture *f = context;

	*value = reg == ATOMISP_PROBE_COMMAND ? f->command | 0xabcd0000U : f->address;
	return 0;
}

static int write_config(void *context, unsigned int reg, atomisp_reg_t value)
{
	struct fixture *f = context;

	f->writes++;
	if (reg == ATOMISP_PROBE_COMMAND) {
		assert(!(value & ~ATOMISP_PROBE_COMMAND_MASK));
		record(f, (value & ATOMISP_PROBE_MEMORY) ? '+' : '-');
		if (!f->discard_enable || !(value & ATOMISP_PROBE_MEMORY))
			f->command = value;
	} else {
		assert(reg == ATOMISP_PROBE_BAR);
		assert(!(f->command & ATOMISP_PROBE_MEMORY));
		record(f, value ? 'B' : 'b');
		f->address = value;
	}
	/* A transaction can take effect even if the caller sees an error. */
	return f->fail_write == f->writes ? -EIO : 0;
}

static int read_status(void *context, atomisp_reg_t *value)
{
	struct fixture *f = context;

	assert(f->address == TRIAL_BASE);
	assert(f->command & ATOMISP_PROBE_MEMORY);
	assert(!(f->command & ATOMISP_PROBE_MASTER));
	record(f, 'r');
	*value = 0xa0;
	return f->fail_read ? -ENODATA : 0;
}

static const struct atomisp_window_ops ops = {
	.read_config = read_config,
	.write_config = write_config,
	.read_status = read_status,
};

static void test(struct fixture fixture, int expected, bool fault,
		 const char *trace)
{
	atomisp_reg_t status = 0;
	bool restore_failed;
	int ret;

	ret = atomisp_probe_window(&ops, &fixture, TRIAL_BASE, &status, &restore_failed);
	assert(ret == expected);
	assert(restore_failed == fault);
	assert(strcmp(fixture.trace, trace) == 0);
	if (!fault && strcmp(trace, ""))
		assert(fixture.address == 0 && !(fixture.command & ATOMISP_PROBE_MEMORY));
	if (!ret)
		assert(status == 0xa0 && fixture.command == 0x400);
}

int main(void)
{
	assert(atomisp_window_access_check(0x80000103U) == 0);
	assert(atomisp_window_access_check(0x40000103U) == -EACCES);
	assert(atomisp_window_access_check(0xc0000103U) == -EACCES);
	assert(atomisp_window_access_check(UINT32_MAX) == -ENODATA);
	test((struct fixture){ .command = 0x400 }, 0, false, "B+r-b");
	test((struct fixture){ .command = ATOMISP_PROBE_MASTER }, -EBUSY, false, "");
	test((struct fixture){ .command = ATOMISP_PROBE_MEMORY }, -EBUSY, false, "");
	test((struct fixture){ .address = TRIAL_BASE }, -EBUSY, false, "");
	test((struct fixture){ .fail_write = 1 }, -EIO, false, "Bb");
	test((struct fixture){ .fail_write = 2 }, -EIO, false, "B+-b");
	test((struct fixture){ .discard_enable = true }, -EIO, false, "B+-b");
	test((struct fixture){ .fail_read = true }, -ENODATA, false, "B+r-b");
	test((struct fixture){ .fail_write = 3 }, -EIO, true, "B+r-");
	test((struct fixture){ .fail_write = 4 }, -EIO, true, "B+r-b");
	puts("14 offline AtomISP window access cases passed");
	return 0;
}
