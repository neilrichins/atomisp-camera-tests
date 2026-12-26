# AtomISP Video4Linux2 snapshot trial

This module exposes a root-only Video4Linux2 (V4L2) capture device on HP board `815D`. It offers one 640 × 480 snapshot per stream start. The `BA10` format stores each 10-bit green-red-blue-green (GRBG) Bayer sample in a little-endian 16-bit word. Each row is 1,280 bytes, and each frame is 614,400 bytes.

## Build

Prepare the [graphics ownership and raw-copy trial](../ownership/README.md#buffered-640--480-color-bar-capture) and build its patched graphics and AtomISP ownership modules. Set `KERNEL_HEADERS` to the prepared kernel build directory and `I915_BUILD` to the graphics module build directory containing `Module.symvers`. Build the sensor and video modules from this directory using the same compiler and kernel headers as the ownership module.

```sh
sensor_dir=$(cd ../sensor && pwd)
make -C "$KERNEL_HEADERS" M="$sensor_dir" modules
make -C "$KERNEL_HEADERS" M="$PWD" \
    KBUILD_EXTRA_SYMBOLS="$I915_BUILD/Module.symvers $sensor_dir/Module.symvers" modules
```

## Capture and reopen

Use the supervised text-only boot, temporary firmware, separate control connection, watchdog and stock fallback described in the ownership trial. Start with the camera sensor unbound. In a root shell, load the sensor in managed mode with its built-in color bars, then load the video module.

```sh
modprobe videobuf2-vmalloc
modprobe videobuf2-v4l2
insmod ../sensor/mt9m114_id_test.ko reset_gpio=1 managed=1
insmod ./atomisp_vga_v4l2.ko
v4l2-ctl --list-devices
```

Set `node` to the character device listed under `AtomISP VGA diagnostic`. Each invocation opens and closes the device independently.

```sh
v4l2-ctl --device "$node" --get-fmt-video
for output in first.grbg10 second.grbg10; do
    timeout 10s v4l2-ctl --device "$node" --stream-mmap=2 --stream-poll \
        --stream-count=1 --stream-to="$output" || exit 1
    test "$(wc -c < "$output")" -eq 614400 || exit 1
done
rmmod atomisp_vga_v4l2
rmmod mt9m114_id_test
```

Check the kernel log for two completed 24-frame bursts, firmware termination, and verified suspend after each capture. Reboot to the stock entry after the trial. If the kernel reports unverified restoration, use the fallback reboot before another camera operation.

## Capture a live scene

For a lit scene, load the sensor in managed mode with its verified manual exposure. Use this command in place of the sensor `insmod` in the capture procedure above, then repeat the same two independent captures.

```sh
insmod ../sensor/mt9m114_id_test.ko reset_gpio=1 managed=1 scene=1 scene_manual=1
```

Check for `live-scene mode` in the sensor log. The output files contain the raw Bayer mosaic. To view them as color images, demosaic the `BA10` data and rotate the preview 180 degrees if needed for the sensor's mounting orientation. The capture device returns the sensor's native orientation.

## Architecture

The video module uses the Linux videobuf2 memory-mapped queue. The [ownership backend](../ownership/byt_pm_backend.c) holds the hardware claim for the capture, validates the firmware's returned descriptors and pixel data, then copies the final frame into the queued V4L2 buffer. The [sensor driver](../sensor/mt9m114_id_test.c) starts the built-in pattern once the AtomISP receiver is ready and returns the sensor to standby during teardown. The ownership backend verifies firmware termination and register restoration before suspending the imaging unit.

The module implements bounded raw Bayer capture. Applications that require continuous streaming or processed pixel formats need additional driver support.

## Result

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, two separate `v4l2-ctl` opens in one boot each returned one 614,400-byte frame. Both frames contained the same white, yellow, cyan, and green bars. They matched byte for byte, and all 307,200 samples in each frame were within the 10-bit range. The kernel reported 24 of 24 firmware buffers returned per capture, successful firmware termination after the stream-stop timeout, register restoration, and sensor standby. This trial used only the sensor's built-in test pattern.

A separate live-scene trial on the same board and kernel returned two distinct 614,400-byte frames from two separate opens of `/dev/video0` in one boot. Both decoded images showed the scene clearly, and each raw frame contained 307,200 valid samples spanning the full 10-bit range. The kernel confirmed live-scene mode, a complete 24-frame firmware burst, successful firmware termination, and sensor standby for both opens.
