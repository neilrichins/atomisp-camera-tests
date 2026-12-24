# AtomISP firmware registration test

This experimental module checks whether Linux can locate the Bay Trail Atom Image Signal Processor (AtomISP) below the Intel graphics device in the Advanced Configuration and Power Interface (ACPI) namespace, read its memory range, and register an isolated platform device. It supports Intel graphics device ID `8086:0f31` and camera processor IDs `0f38` and `0f39`.

The module copies the firmware memory range as test metadata. It leaves the range unclaimed and unmapped. This test exercises registration only. Interrupt forwarding, hardware access, driver binding, and frame capture require further work.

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
