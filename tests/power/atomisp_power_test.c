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
#define ISP_FUSE_DISABLED BIT(26)
#define BAY_TRAIL_ISP_CONFIG_PORT 0x1c

static bool cycle;
module_param(cycle, bool, 0400);
MODULE_PARM_DESC(cycle, "Temporarily power on an idle Bay Trail ISP, then restore it");

static bool check_config_base;
module_param(check_config_base, bool, 0400);
MODULE_PARM_DESC(check_config_base, "During a power cycle, read the ISP sideband base once");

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

static int isp_find_firmware_child(resource_size_t *firmware_base)
{
	struct pci_dev *graphics;
	struct pci_dev *isp;
	struct acpi_device *device;
	struct resource_entry *entry;
	LIST_HEAD(resources);
	acpi_handle handle;
	unsigned long long address;
	unsigned long long status;
	bool found;
	int ret;

	isp = pci_get_device(PCI_VENDOR_ID_INTEL, 0x0f38, NULL);
	if (isp) {
		pci_dev_put(isp);
		return -ENODEV;
	}
	isp = pci_get_device(PCI_VENDOR_ID_INTEL, 0x0f39, NULL);
	if (isp) {
		pci_dev_put(isp);
		return -ENODEV;
	}

	graphics = pci_get_device(PCI_VENDOR_ID_INTEL, 0x0f31, NULL);
	if (!graphics)
		return -ENODEV;
	found = ACPI_HANDLE(&graphics->dev) &&
		ACPI_SUCCESS(acpi_get_handle(ACPI_HANDLE(&graphics->dev),
					     "ISP0", &handle)) &&
		ACPI_SUCCESS(acpi_evaluate_integer(handle, "_ADR", NULL, &address)) &&
		address == 0x0f38 &&
		ACPI_SUCCESS(acpi_evaluate_integer(handle, "_STA", NULL, &status)) &&
		(status & ACPI_STA_DEVICE_PRESENT);
	pci_dev_put(graphics);
	if (!found)
		return -ENODEV;

	device = acpi_fetch_acpi_dev(handle);
	if (!device)
		return -ENODEV;

	ret = acpi_dev_get_resources(device, &resources, NULL, NULL);
	if (ret < 0)
		return ret;

	ret = -ENXIO;
	resource_list_for_each_entry(entry, &resources) {
		if (resource_type(entry->res) == IORESOURCE_MEM && entry->res->start) {
			*firmware_base = entry->res->start;
			ret = 0;
			break;
		}
	}
	acpi_dev_free_resource_list(&resources);
	return ret;
}

static int isp_read_config_base(resource_size_t firmware_base)
{
	u32 config_value;
	int ret;

	ret = iosf_mbi_read(BAY_TRAIL_ISP_CONFIG_PORT, MBI_REG_READ,
			    PCI_BASE_ADDRESS_0, &config_value);
	if (ret) {
		pr_err("atomisp_power_test: sideband base read failed (%d)\n", ret);
		return ret;
	}

	if (config_value == U32_MAX || !(config_value & PCI_BASE_ADDRESS_MEM_MASK)) {
		pr_info("atomisp_power_test: powered sideband base unavailable (%s)\n",
			config_value == U32_MAX ? "all ones" : "zero base");
		return -ENODATA;
	}

	if ((config_value & (PCI_BASE_ADDRESS_SPACE_IO |
			     PCI_BASE_ADDRESS_MEM_TYPE_MASK)) ||
	    (config_value & PCI_BASE_ADDRESS_MEM_MASK) != firmware_base) {
		pr_err("atomisp_power_test: powered sideband base differs from firmware\n");
		return -ERANGE;
	}

	pr_info("atomisp_power_test: powered sideband base matches firmware\n");
	return 0;
}

static int __init atomisp_power_test_init(void)
{
	resource_size_t firmware_base;
	u32 state;
	int ret;
	int restore;

	if (!iosf_mbi_available())
		return -ENODEV;
	if (check_config_base && !cycle)
		return -EINVAL;
	ret = isp_find_firmware_child(&firmware_base);
	if (ret)
		return ret;

	iosf_mbi_punit_acquire();
	ret = isp_read_power(&state);
	if (ret)
		goto release;

	pr_info("atomisp_power_test: initial request=%u status=%u\n",
		state & ISP_POWER_MASK, isp_status(state));
	if (!cycle)
		goto release;

	if (state & ISP_FUSE_DISABLED) {
		pr_err("atomisp_power_test: firmware reports the ISP disabled\n");
		ret = -ENODEV;
		goto release;
	}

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

	if (!ret && check_config_base)
		ret = isp_read_config_base(firmware_base);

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
