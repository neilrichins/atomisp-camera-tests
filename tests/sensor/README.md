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

## Bounded sensor stream test

The optional `stream_test=1` parameter requires `reset_gpio=1` and the same verified active-low reset wiring. The module configures the legacy 640 × 480 RAW10 serial mode, selects the sensor's built-in solid color bars, and checks for sensor state `0x31`. It reads the sensor's frame heartbeat twice, 250 ms apart. It then requests standby, checks for state `0x52`, and verifies that the heartbeat stops. Unload the module after each trial so the firmware can release the sensor's power resources.

```sh
sudo insmod ./mt9m114_id_test.ko reset_gpio=1 stream_test=1
sudo rmmod mt9m114_id_test
```

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, the sensor reported streaming and its heartbeat advanced by 20 during the sampling interval. It then reported standby, and its power state returned to `D3hot` after unload. The heartbeat is a sensor-side observation. The test stores no image data. [MT9M114 register reference, sensor heartbeat and system manager](https://cdck-file-uploads-canada1.s3.dualstack.ca-central-1.amazonaws.com/flex029/uploads/openmv1/original/2X/2/2e8b6c85f3ac9bcf196e2b96f26dd01ea44e90dc.pdf#page=47)

The test verifies the serial output mode and noncontinuous clock with sensor register readback. [Linux sensor output setup](https://github.com/torvalds/linux/blob/19ccdec18fd37b0d8444f1eccf231f2e344450a2/drivers/media/i2c/mt9m114.c)

Set `small_frame=1` with `stream_test=1` to use a 48 × 48 crop of the legacy RAW10 mode for the on-chip capture-buffer test. The test verifies the width and height in the sensor registers after the stream starts. On HP board `815D`, the sensor reported the requested dimensions, its heartbeat advanced, and it returned to standby and then `D3hot`.

Use `stream_observe_ms=1600` to keep the color bars running while a separate receiver test requests shutdown. The default is 250 milliseconds, and the test accepts 250 through 2,000 milliseconds. On the same board, a 1,600-millisecond trial advanced the heartbeat by 113 and verified standby and `D3hot` afterward.

### Opt-in live scene

Add `scene=1` to the full-size bounded stream test to select normal sensor operation. Add `scene_manual=1` to select manual exposure with a default of 450 lines and twice-unity analog gain. Color bars remain the default. Use the [live-scene capture trial](../ownership/README.md#opt-in-live-scene-export) to retrieve the raw output from the imaging processor.

Set `scene_exposure_lines` when loading the sensor module or write a new value after stopping a managed capture. The accepted range is 1 to 1,278 lines in the 640 × 480 mode and 1 to 773 lines for 1280 × 720 snapshots and streams. A value within the parameter's write range can still be rejected when starting a 720p capture. The driver checks this before starting the imaging unit and uses the same exposure value throughout that capture. The sensor log records the requested setting and the register readback.

```bash
printf '%s\n' 150 | sudo tee /sys/module/mt9m114_id_test/parameters/scene_exposure_lines
```

In a supervised HP board `815D` trial on Debian kernel `6.1.0-59-amd64`, the parameter accepted 1 and 1,278 lines and rejected 0 and 1,279. The previous setting of 450 lines remained after both rejections. Four subsequent live captures read back 450, 150, 900 and 450 integration lines from the physical sensor. The analog gain code was the same in all four captures, and each stream verified firmware termination and sensor standby. The 900-line capture clipped some highlights in the test scene. The scene lighting and content were uncontrolled, so these captures establish control response without calibrating exposure or color.

- [Upstream sensor chip-ID check](https://github.com/torvalds/linux/blob/v7.2/drivers/media/i2c/mt9m114.c)
- [Legacy sensor reset sequence](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/i2c/atomisp-mt9m114.c)
