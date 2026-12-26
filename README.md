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

## Where to look for a used tablet

**List published 26 December 2026.** Stock status reflects what the sellers' sites showed at publication and can change. The exact model is the **HP Pavilion x2 Detachable 10-n053na (`M4S67EA#ABU`)**. If buying to test this driver, ask the seller for the product number and system board ID from the firmware's System Information screen. The project verified capture on board `815D` in the configuration above. The related models below have no recorded driver test in this project.

| Region | Reseller | Listing or stock status at publication |
| --- | --- | --- |
| United States | [PayMore](https://paymore.com/shop/category/laptops/) | Local used-electronics stores. No matching tablet stock confirmed. |
| United States | [Newegg](https://www.newegg.com/hp-pavilion-touch-screen-intel-atom-z3736f-intel-hd-graphics-2gb-memory-64-gb-emmc-ssd/p/N82E16834264501) | Refurbished `10-n023dx` marked out of stock. |
| United States | [Pawn America](https://www.pawnamerica.com/Product/Id/7546) | Used `10-k077nr` marked sold out. |
| Canada | [PayMore Canada](https://paymore.ca/locations/) | Local used-electronics stores. No matching tablet stock confirmed. |
| France | [Fnac](https://www.fnac.com/Tablette-PC-HP-Pavilion-x2-10-n208nf-10-1-Tactile/a8967523/w-4) | `10-n208nf` marked unavailable online and in stores. |
| Australia | [Cash Converters](https://www.cashconverters.com.au/shop) | Second-hand stores and online shop. No matching tablet stock confirmed. |
| New Zealand | [Cash Converters](https://www.cashconverters.co.nz/buy/) | Second-hand stores and online shop. No matching tablet stock confirmed. |
| Japan | [Thanks Electronic](https://thanks-electronic.com/?pid=103595703) | Used `10-n000` series variant listed at ¥66,308 with a 30-day functional warranty. The shop confirms stock by email. |

## What works on Linux

- **Snapshots.** Standard `v4l2-ctl` captured two real 640 × 480 frames on separate opens of `/dev/video0` in one boot. Sensor-generated color bars also passed.
- **Live streaming.** Two supervised 10-second streams delivered 421 and 423 frames at roughly 42 frames per second with no gaps in the reported frame sequence. Both streams stopped cleanly, and the camera reopened without rebooting.
- **Live preview.** FFplay displayed sensor color bars and a moving live scene after userspace conversion to packed 4:2:2 color (`yuyv422`). See the [preview procedure](tests/v4l2/README.md#live-color-preview-with-ffplay).
- **Webcam device.** FFplay and FFmpeg opened the [YUYV loopback device](tests/v4l2/README.md#use-a-standard-webcam-app-through-a-loopback-device) on the HP as an ordinary user and received live frames. Cheese compatibility remains unresolved.
- **Current scope.** The experimental hardware driver outputs raw 10-bit Bayer (`BA10`). Streaming is opt-in and limited to 20 seconds per run. Normal-boot installation remains unverified. Other Pavilion x2 models and board revisions have no recorded capture result in this repository.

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
