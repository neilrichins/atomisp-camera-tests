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

## Experimental base-address write and readback

The explicit options `cycle=1 verify_config_base_write=1` select a single configuration write and restoration test for HP board `815D`. The module needs an unclaimed, aligned 4 MiB memory window from the Advanced Configuration and Power Interface (ACPI) tables. It checks the sideband vendor and device ID, requires memory decoding and bus mastering to be disabled, and only writes when the initial Base Address Register (BAR) is zero.

The test writes the firmware-supplied address and compares the full register on readback. After any write attempt it writes back the saved register value and verifies restoration before returning the processor to its original off state. The kernel log reports the address readback, register restoration, and power restoration separately. The test only uses the sideband configuration interface. It leaves the processor's command and interrupt registers untouched and does not access the camera register window.

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, the processor accepted the firmware-supplied address and returned it on readback. The probe restored the original zero register and verified it before powering the processor off. A second read-only insertion confirmed the original power request and status. This result verifies the address register only. Register-window access, firmware startup, interrupts, and frame capture still need separate tests.

The tablet responded throughout the probe and the immediate power check. It became unreachable on a later check. It had also required a restart after a freeze before this probe ran. System stability after the probe remains unverified.

## Follow-up control and watchdog recovery

After an hour on the same boot with the probe unloaded, the tablet ran `cycle=1 check_config_base=1` once. The zero base and the return to off were confirmed again. It then became unreachable and rebooted. Linux reported watchdog boot status `0x20` (`WDIOF_CARDRESET`) after recovery. The streamed kernel log captured the test and restoration before the connection dropped. The control confirms that this instability can occur without a base-address write. The power transition and the sideband read remain possible contributors.
