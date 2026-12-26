# Linux camera driver for the HP Pavilion x2 10-n053na

This repository contains an experimental Linux webcam driver and diagnostic tools for the built-in MT9M114 camera on the HP Pavilion x2 Detachable 10-n053na. The driver uses the Intel Atom Image Signal Processor (AtomISP) on Bay Trail and exposes a Video4Linux2 (V4L2) capture device. Real snapshots and short live streams were tested on the retail tablet listed below.

## Tested hardware

| Item | Tested configuration |
| --- | --- |
| Retail model | HP Pavilion x2 Detachable 10-n053na |
| HP product number | `M4S67EA#ABU` |
| Form factor and display | 2-in-1 tablet with a detachable keyboard and a 10.1-inch, 1280 × 800 touchscreen |
| Processor | Intel Atom Z3736F (Bay Trail), four cores at 1.33 GHz |
| Memory and built-in storage | 2 GB memory and 32 GB embedded MultiMediaCard (eMMC) storage |
| System board and firmware | `815D`, Basic Input/Output System (BIOS) `F.15` |
| Camera | Built-in MT9M114 sensor, firmware device ID `INT33F0` |
| Linux environment | Debian 12 (Bookworm), kernel `6.1.0-59-amd64` |

The retail model and product number are matched against the tablet's firmware and the [Laptops Direct product listing](https://www.laptopsdirect.co.uk/hewlett-packard-a1-refurbished-hp-10-n053na-intel-atom-z3736f-1.33ghz-2gb-3-a1-m4s67ea-w8/version.asp).

## What works on Linux

- **Snapshots.** Standard `v4l2-ctl` captured two real 640 × 480 frames on separate opens of `/dev/video0` in one boot. Sensor-generated color bars also passed.
- **Live streaming.** Two supervised 10-second streams delivered 421 and 423 frames at roughly 42 frames per second with no gaps in the reported frame sequence. Both streams stopped cleanly, and the camera reopened without rebooting.
- **Current scope.** The experimental driver outputs raw 10-bit Bayer (`BA10`). Streaming is opt-in and limited to 20 seconds per run. Standard camera-app preview and normal-boot installation remain unverified. Other Pavilion x2 models and board revisions have no recorded capture result in this repository.

See the [capture procedure and hardware results](tests/v4l2/README.md#result).

## Get started

On Linux, compare the product number and board name before attempting the driver trial.

```sh
cat /sys/class/dmi/id/product_sku /sys/class/dmi/id/board_name
```

Run the diagnostic from the repository root.

```sh
./tests/check-camera.sh
```

The read-only script requires no administrator privileges. It checks sensor enumeration, driver binding, and video device presence. Use the [build and supervised capture instructions](tests/v4l2/README.md) to verify actual frames. They describe the temporary test boot and fallback to the stock system.

## Driver and test layout

- The [V4L2 module and capture checker](tests/v4l2/README.md) expose and exercise the video device.
- The [graphics ownership backend](tests/ownership/README.md) patches the Intel `i915` graphics driver to claim the imaging unit and manages its firmware, buffers and power.
- The [MT9M114 sensor module](tests/sensor/README.md) identifies and configures the physical camera.
- The [diagnostic index](tests/README.md) covers the separate registration, firmware, power and interrupt tests.

## Contributing

Share reusable tests and fixes verified on hardware. Include the kernel version, generic hardware model, and the result of the relevant test. Review each staged change before publishing. Keep hostnames, network addresses, serial numbers, credentials, personal paths, raw logs, firmware dumps, and camera captures out of the repository.

Code is licensed under GPL-2.0-only.
