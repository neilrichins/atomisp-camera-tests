# Bay Trail AtomISP power test

This temporary kernel module queries the Intel power controller for the Atom Image Signal Processor (AtomISP). It matches a Bay Trail graphics device with a present firmware child at `ISP0`. It skips systems where the processor already appears as a separate Peripheral Component Interconnect (PCI) device.

## Build and run

Use the headers for the running Linux kernel:

```sh
make -C "/lib/modules/$(uname -r)/build" M="$PWD" modules
sudo insmod ./atomisp_power_test.ko
sudo dmesg | grep 'atomisp_power_test:' | tail -n 4
sudo rmmod atomisp_power_test
```

By default, the module reads the processor's power request and status. Passing `cycle=1` requires both values to report off. The test requests power-on, waits for acknowledgment, then requests the original off state and verifies it. It uses the power-controller sequence from the [upstream AtomISP power driver](https://github.com/torvalds/linux/blob/v6.1/drivers/platform/x86/intel/atomisp2/pm.c). It does not access the processor's memory window, load camera firmware, or enable interrupts.

## Verified result

On a Bay Trail tablet with Debian kernel `6.1.0-59-amd64`, the status initially reported off. The controller acknowledged the transition to on and the return to off. A second module insertion in read-only mode independently confirmed the original off state.

## Interrupt follow-up

A separate experimental test reached the powered-on state but returned an input/output error while checking the firmware-provided interrupt-register window. No camera interrupt was confirmed. A repeat timed out waiting for power-on acknowledgment. The controller acknowledged restoration to off in both runs. The published module remains a power-only test.

## Optional powered base-address check

The option `cycle=1 check_config_base=1` adds one sideband configuration read after the power controller confirms the on state. The test compares the result with the memory range declared by firmware, then restores the off state whether the check succeeds or fails. It avoids accessing the processor's memory window or enabling interrupts.

On the test Bay Trail tablet, the power controller acknowledged on, the configuration register returned a zero base, and the controller acknowledged restoration to off. This test did not establish a usable register mapping. The presence of a firmware resource and an acknowledged power transition do not establish that the address is programmed in the processor's configuration registers.

The power and sideband sequence was checked against the [HP camera driver package](https://ftp.hp.com/pub/softpaq/sp72501-73000/sp72640.html).
