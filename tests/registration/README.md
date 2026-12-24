# AtomISP firmware registration test

This experimental module checks whether Linux can locate the Bay Trail Atom Image Signal Processor (AtomISP) below the Intel graphics device in the Advanced Configuration and Power Interface (ACPI) namespace, read its memory range, and register an isolated platform device. It supports Intel graphics device ID `8086:0f31` and camera processor IDs `0f38` and `0f39`.

The module copies the firmware memory range as test metadata. It leaves the range unclaimed and unmapped. The default test exercises registration only. The optional firmware check binds an isolated diagnostic driver. Interrupt forwarding, hardware access, production driver binding, and frame capture require further work.

## Build and run

Install the headers for the running Linux kernel and a matching build toolchain. From this directory:

```sh
make -C "/lib/modules/$(uname -r)/build" M="$PWD" modules
sudo insmod ./atomisp_acpi_probe.ko
test -d /sys/bus/platform/devices/atomisp-acpi-test
sudo rmmod atomisp_acpi_probe
test ! -e /sys/bus/platform/devices/atomisp-acpi-test
```

The test device should be present after insertion and absent after removal. Keep the module local to the test session.

The resource discovery approach is based on [Andy Shevchenko's experimental i915 patch](https://lkml.iu.edu/2111.0/01040.html).

## Verified result

On a Bay Trail tablet running Debian kernel `6.1.0-59-amd64`, the module built with extra compiler warnings enabled. Inserting it created the test platform device, the graphics device stayed bound to `i915`, and removing the module removed the test device. Camera capture remains untested by this module.

## Optional firmware file test

Use the [Bay Trail firmware in the Linux firmware collection](https://gitlab.com/kernel-firmware/linux-firmware/-/blob/main/intel/ipu/shisp_2400b0_v21.bin). The normal Linux 7.2 AtomISP search path for this file is `intel/ipu/shisp_2400b0_v21.bin` under the system firmware directory.

```sh
sudo insmod ./atomisp_acpi_probe.ko check_firmware=1
readlink /sys/bus/platform/devices/atomisp-acpi-test/driver
cat /sys/module/atomisp_acpi_probe/parameters/firmware_result
sudo rmmod atomisp_acpi_probe
```

A result of `0` means the kernel read the file. A result of `-2` means the file was missing. Both results and the diagnostic driver binding were verified on a Bay Trail tablet with Debian kernel `6.1.0-59-amd64`, before and after temporarily providing the file. The diagnostic releases the file after the request. It does not validate the firmware format, upload firmware to the image processor, or initialise the sensor.

[Linux 7.2 AtomISP](https://github.com/torvalds/linux/blob/v7.2/drivers/staging/media/atomisp/pci/atomisp_v4l2.c) uses Peripheral Component Interconnect (PCI) configuration registers for hardware setup, interrupts, and power transitions. A platform-device port needs equivalents for those operations. The isolated test does not provide them.
