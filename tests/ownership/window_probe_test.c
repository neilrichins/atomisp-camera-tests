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

struct mmu_fixture {
	atomisp_reg_t bases[2];
	unsigned int writes, discard_write;
	unsigned int checks;
	bool alias;
	bool fail_check;
	bool retain_bases;
};

static atomisp_reg_t read_mmu_base(void *context, unsigned int unit)
{
	struct mmu_fixture *f = context;

	return f->bases[f->alias ? 0 : unit];
}

static void write_mmu_base(void *context, unsigned int unit, atomisp_reg_t value)
{
	struct mmu_fixture *f = context;

	if (++f->writes != f->discard_write)
		f->bases[f->alias ? 0 : unit] = value;
}

static int check_mmu_bases(void *context, bool *retain_bases)
{
	struct mmu_fixture *f = context;

	assert(f->bases[0] == 0x1234 && f->bases[1] == 0x1234);
	f->checks++;
	*retain_bases = f->retain_bases;
	return f->fail_check ? -ENODATA : 0;
}

static void test_mmu(struct mmu_fixture fixture, atomisp_reg_t page_number,
		     int expected, bool fault, unsigned int writes)
{
	const struct atomisp_mmu_base_ops mmu_ops = {
		.read = read_mmu_base,
		.write = write_mmu_base,
		.check = check_mmu_bases,
	};
	bool restore_failed;
	int ret;

	ret = atomisp_probe_mmu_bases(&mmu_ops, &fixture, page_number, &restore_failed);
	assert(ret == expected);
	assert(restore_failed == fault);
	assert(fixture.writes == writes);
	assert(fixture.checks == ((writes == 4 && fixture.discard_write != 2) ||
				  fixture.retain_bases));
	if (writes && !fault)
		assert(fixture.bases[0] == 0 && fixture.bases[1] == 0);
	if (fault && !fixture.retain_bases)
		assert((fixture.bases[0] == 0) != (fixture.bases[1] == 0));
	if (fixture.retain_bases)
		assert(fixture.bases[0] == page_number && fixture.bases[1] == page_number);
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
	test_mmu((struct mmu_fixture){ 0 }, 0x1234, 0, false, 4);
	test_mmu((struct mmu_fixture){ 0 }, 0, -EINVAL, false, 0);
	test_mmu((struct mmu_fixture){ 0 }, 0x1000000, -EINVAL, false, 0);
	test_mmu((struct mmu_fixture){ .bases = { 1, 0 } }, 0x1234, -EBUSY, false, 0);
	test_mmu((struct mmu_fixture){ .bases = { 0, 1 } }, 0x1234, -EBUSY, false, 0);
	test_mmu((struct mmu_fixture){ .alias = true }, 0x1234, -EIO, false, 3);
	test_mmu((struct mmu_fixture){ .discard_write = 1 }, 0x1234, -EIO, false, 3);
	test_mmu((struct mmu_fixture){ .discard_write = 2 }, 0x1234, -EIO, false, 4);
	test_mmu((struct mmu_fixture){ .discard_write = 3 }, 0x1234, -EIO, true, 4);
	test_mmu((struct mmu_fixture){ .discard_write = 4 }, 0x1234, -EIO, true, 4);
	test_mmu((struct mmu_fixture){ .fail_check = true }, 0x1234, -ENODATA, false, 4);
	test_mmu((struct mmu_fixture){ .retain_bases = true }, 0x1234, -EIO, true, 2);
	puts("14 offline AtomISP window access cases passed");
	puts("12 offline AtomISP MMU base cases passed");
	return 0;
}
