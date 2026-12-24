# MT9M114 sensor identification test

This temporary Linux driver checks whether an MT9M114 sensor answers on its Inter-Integrated Circuit (I²C) control bus. It matches the firmware identifier `INT33F0` and reads the chip ID at register `0x0000`. The expected value is `0x2481`. The test uses the kernel's normal Advanced Configuration and Power Interface (ACPI) power-domain handling.

## Build and run

Use the headers for the running Linux kernel. Run the test only when the sensor has no driver bound.

```sh
make -C "/lib/modules/$(uname -r)/build" M="$PWD" modules
sudo insmod ./mt9m114_id_test.ko
sudo dmesg | grep 'mt9m114-id-test' | tail -n 3
sudo rmmod mt9m114_id_test
```

On boards whose firmware describes a single output pin **verified as the active-low sensor reset**, the optional `reset_gpio=1` argument pulses that pin before the read. The driver requires the pin to be configured as an output and restores its previous level when it releases the sensor. Use the default mode when the reset wiring is unknown.

## Verified result

On a Bay Trail tablet running Debian kernel `6.1.0-59-amd64`, the default read failed with `EREMOTEIO`. With the verified reset pin pulsed, the sensor returned `0x2481` and bound to the test driver. The firmware power state changed from `D3hot` to `D0` during the test and returned to `D3hot` after unloading.

This verifies sensor communication. Image transfer, AtomISP interrupt delivery, and frame capture are outside this test.

- [Upstream sensor chip-ID check](https://github.com/torvalds/linux/blob/v7.2/drivers/media/i2c/mt9m114.c)
- [Legacy sensor reset sequence](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/i2c/atomisp-mt9m114.c)
