// SPDX-License-Identifier: GPL-2.0-only
#include <linux/acpi.h>
#include <linux/firmware.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/platform_device.h>

#define BAY_TRAIL_GRAPHICS_ID 0x0f31
#define BAY_TRAIL_ISP_ID 0x0f38
#define BAY_TRAIL_ISP_ALT_ID 0x0f39

struct atomisp_probe_data {
	resource_size_t mmio_start;
	resource_size_t mmio_size;
};

static struct platform_device *probe_device;
static bool check_firmware;
static int firmware_result = -EINPROGRESS;

module_param(check_firmware, bool, 0444);
MODULE_PARM_DESC(check_firmware, "Bind a test driver and request the Bay Trail firmware");
module_param(firmware_result, int, 0444);
MODULE_PARM_DESC(firmware_result, "Firmware request result (0 or negative errno)");

static int atomisp_test_firmware_probe(struct platform_device *device)
{
	const struct firmware *firmware;

	firmware_result = request_firmware_direct(&firmware,
						   "intel/ipu/shisp_2400b0_v21.bin",
						   &device->dev);
	if (!firmware_result)
		release_firmware(firmware);

	/* Keep the diagnostic bound so users can read the request result. */
	return 0;
}

static struct platform_driver atomisp_test_firmware_driver = {
	.probe = atomisp_test_firmware_probe,
	.driver = {
		.name = "atomisp-acpi-test",
		.probe_type = PROBE_FORCE_SYNCHRONOUS,
	},
};

static int __init atomisp_acpi_probe_init(void)
{
	struct atomisp_probe_data data = {};
	struct resource_entry *entry;
	struct pci_dev *graphics;
	struct acpi_device *isp;
	acpi_handle handle;
	unsigned long long address;
	unsigned long long status;
	LIST_HEAD(resources);
	int ret = -ENODEV;

	graphics = pci_get_device(PCI_VENDOR_ID_INTEL, BAY_TRAIL_GRAPHICS_ID,
				  NULL);
	if (!graphics)
		return -ENODEV;

	if (!ACPI_HANDLE(&graphics->dev) ||
	    ACPI_FAILURE(acpi_get_handle(ACPI_HANDLE(&graphics->dev),
					 "ISP0", &handle)))
		goto put_graphics;

	if (ACPI_FAILURE(acpi_evaluate_integer(handle, "_STA", NULL, &status)) ||
	    !(status & ACPI_STA_DEVICE_PRESENT))
		goto put_graphics;

	if (ACPI_FAILURE(acpi_evaluate_integer(handle, "_ADR", NULL, &address)) ||
	    (address != BAY_TRAIL_ISP_ID && address != BAY_TRAIL_ISP_ALT_ID))
		goto put_graphics;

	isp = acpi_fetch_acpi_dev(handle);
	if (!isp)
		goto put_graphics;

	ret = acpi_dev_get_resources(isp, &resources, NULL, NULL);
	if (ret < 0)
		goto put_graphics;

	resource_list_for_each_entry(entry, &resources) {
		if (resource_type(entry->res) == IORESOURCE_MEM &&
		    entry->res->start && entry->res->end >= entry->res->start) {
			data.mmio_start = entry->res->start;
			data.mmio_size = resource_size(entry->res);
			break;
		}
	}
	acpi_dev_free_resource_list(&resources);

	ret = -ENXIO;
	if (!data.mmio_size)
		goto put_graphics;

	/*
	 * Keep the firmware range as metadata. The probe must not reserve,
	 * map, or touch it, or bind to a production capture driver.
	 */
	if (check_firmware) {
		ret = platform_driver_register(&atomisp_test_firmware_driver);
		if (ret)
			goto put_graphics;
	}

	probe_device = platform_device_register_data(&graphics->dev,
						     "atomisp-acpi-test",
						     PLATFORM_DEVID_NONE,
						     &data, sizeof(data));
	ret = PTR_ERR_OR_ZERO(probe_device);
	if (ret && check_firmware)
		platform_driver_unregister(&atomisp_test_firmware_driver);
	if (!ret)
		pr_info("atomisp_acpi_probe: registered test device with a firmware memory range\n");

put_graphics:
	pci_dev_put(graphics);
	return ret;
}

static void __exit atomisp_acpi_probe_exit(void)
{
	platform_device_unregister(probe_device);
	if (check_firmware)
		platform_driver_unregister(&atomisp_test_firmware_driver);
}

module_init(atomisp_acpi_probe_init);
module_exit(atomisp_acpi_probe_exit);

MODULE_DESCRIPTION("Non-capturing Bay Trail AtomISP firmware registration test");
MODULE_LICENSE("GPL");
