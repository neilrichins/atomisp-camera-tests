// SPDX-License-Identifier: GPL-2.0-only
#include <linux/acpi.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/pci.h>

#include <asm/iosf_mbi.h>

#define ISPSSPM0 0x39
#define ISP_POWER_MASK 0x3
#define ISP_STATUS_SHIFT 24
#define ISP_POWER_ON 0
#define ISP_POWER_OFF 3

static bool cycle;
module_param(cycle, bool, 0400);
MODULE_PARM_DESC(cycle, "Temporarily power on an idle Bay Trail ISP, then restore it");

static int isp_read_power(u32 *state)
{
	return iosf_mbi_read(BT_MBI_UNIT_PMC, MBI_REG_READ, ISPSSPM0, state);
}

static u32 isp_status(u32 state)
{
	return (state >> ISP_STATUS_SHIFT) & ISP_POWER_MASK;
}

static int isp_set_power(u32 desired)
{
	unsigned long deadline;
	u32 state;
	int ret;

	ret = iosf_mbi_modify(BT_MBI_UNIT_PMC, MBI_REG_READ, ISPSSPM0,
			      desired, ISP_POWER_MASK);
	if (ret)
		return ret;

	deadline = jiffies + msecs_to_jiffies(50);
	do {
		ret = isp_read_power(&state);
		if (ret || isp_status(state) == desired)
			return ret;
		usleep_range(1000, 2000);
	} while (time_before(jiffies, deadline));

	return -ETIMEDOUT;
}

static bool isp_is_firmware_child(void)
{
	struct pci_dev *graphics;
	struct pci_dev *isp;
	acpi_handle handle;
	unsigned long long address;
	unsigned long long status;
	bool found;

	isp = pci_get_device(PCI_VENDOR_ID_INTEL, 0x0f38, NULL);
	if (isp) {
		pci_dev_put(isp);
		return false;
	}
	isp = pci_get_device(PCI_VENDOR_ID_INTEL, 0x0f39, NULL);
	if (isp) {
		pci_dev_put(isp);
		return false;
	}

	graphics = pci_get_device(PCI_VENDOR_ID_INTEL, 0x0f31, NULL);
	if (!graphics)
		return false;
	found = ACPI_HANDLE(&graphics->dev) &&
		ACPI_SUCCESS(acpi_get_handle(ACPI_HANDLE(&graphics->dev),
					     "ISP0", &handle)) &&
		ACPI_SUCCESS(acpi_evaluate_integer(handle, "_ADR", NULL, &address)) &&
		address == 0x0f38 &&
		ACPI_SUCCESS(acpi_evaluate_integer(handle, "_STA", NULL, &status)) &&
		(status & ACPI_STA_DEVICE_PRESENT);
	pci_dev_put(graphics);
	return found;
}

static int __init atomisp_power_test_init(void)
{
	u32 state;
	int ret;
	int restore;

	if (!iosf_mbi_available() || !isp_is_firmware_child())
		return -ENODEV;

	iosf_mbi_punit_acquire();
	ret = isp_read_power(&state);
	if (ret)
		goto release;

	pr_info("atomisp_power_test: initial request=%u status=%u\n",
		state & ISP_POWER_MASK, isp_status(state));
	if (!cycle)
		goto release;

	if ((state & ISP_POWER_MASK) != ISP_POWER_OFF ||
	    isp_status(state) != ISP_POWER_OFF) {
		pr_err("atomisp_power_test: cycle requires an already powered-off ISP\n");
		ret = -EBUSY;
		goto release;
	}

	ret = isp_set_power(ISP_POWER_ON);
	if (!ret)
		pr_info("atomisp_power_test: ISP power-on acknowledged\n");
	else
		pr_err("atomisp_power_test: power-on failed (%d)\n", ret);

	/* Restore the original off state even if the request timed out. */
	restore = isp_set_power(ISP_POWER_OFF);
	if (restore)
		pr_err("atomisp_power_test: power-off restoration failed (%d)\n", restore);
	else
		pr_info("atomisp_power_test: original ISP power-off restored\n");
	if (!ret)
		ret = restore;

release:
	iosf_mbi_punit_release();
	return ret;
}

static void __exit atomisp_power_test_exit(void)
{
}

module_init(atomisp_power_test_init);
module_exit(atomisp_power_test_exit);

MODULE_DESCRIPTION("Bay Trail AtomISP power-controller diagnostic");
MODULE_LICENSE("GPL");
