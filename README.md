# Intel AtomISP Linux webcam driver and diagnostics

This repository contains an experimental Linux webcam driver and diagnostic tools for the Intel Atom Image Signal Processor (AtomISP). The current driver exposes a Video4Linux2 (V4L2) device on the **HP Pavilion x2 Detachable 10-n053na**, a Bay Trail tablet with a built-in MT9M114 camera. We have verified real snapshots and short live streams on this model and welcome testers and maintainers who want to help bring up cameras on other Intel Atom devices.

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

If you are looking for the tested tablet, match product number `M4S67EA#ABU` and system board `815D` on the listing or the firmware's System Information screen.

## Why some Bay Trail boards need the graphics patch

**Try EasyNetDev first** if `./tests/check-camera.sh` reports `Bay Trail AtomISP PCI device enumerated: yes` and the package supports your kernel. EasyNetDev uses Dynamic Kernel Module Support (DKMS) to build the stock AtomISP staging driver, which discovers the camera processor as a standalone Peripheral Component Interconnect (PCI) device. [EasyNetDev package and kernel compatibility](https://github.com/EasyNetDev/atomisp-6.10-dkms) · [Driver notes](https://github.com/EasyNetDev/atomisp-6.10-dkms/blob/main/atomisp/6.12/drivers/staging/media/atomisp/TODO)

The HP Pavilion x2 board `815D` describes its camera processor as `ISP0`, a child of the Intel graphics device in the Advanced Configuration and Power Interface (ACPI) tables. This puts the processor outside the stock driver's PCI discovery path. Our `i915` graphics patch claims the imaging processor through that child so the capture driver can use it. [Graphics ownership and hardware test results](tests/ownership/README.md)

On the HP, the diagnostic reports `yes` for the AtomISP firmware node under graphics and `no` for a Bay Trail AtomISP PCI device. For that configuration on board `815D`, follow our [supervised installation guide](INSTALL.md). Use the diagnostic to record how your board exposes the processor when reporting another model.

## What works on Linux

- **Snapshots.** Standard `v4l2-ctl` captured color bars and live scenes at 640 × 480 and [1280 × 720](tests/v4l2/README.md#capture-and-view-a-live-720p-snapshot). The tablet switched from 640 × 480 to 1280 × 720 and back in one boot.
- **Live streaming at 640 × 480 and 1280 × 720.** Set `continuous=1` and select the resolution through Video4Linux2 (V4L2). The 720p mode uses the shorter sensor readout and preloads two firmware output buffers. [Streaming and reopen procedure](tests/v4l2/README.md#stream-and-reopen)
- **1280 × 960 capture and preview.** The release candidate provides supervised raw capture at this resolution with `full_height=1`. FFplay displayed about 13.6 frames per second through the virtual webcam on the HP. [Raw capture](tests/v4l2/README.md#capture-at-1280x960) · [FFplay preview](tests/v4l2/README.md#preview-1280x960-through-the-loopback)
- **Live preview.** FFplay displayed sensor color bars and a moving live scene after userspace conversion to packed 4:2:2 color (`yuyv422`). See the [preview procedure](tests/v4l2/README.md#live-color-preview-with-ffplay).
- **Webcam device.** FFplay opened the [YUYV loopback device](tests/v4l2/README.md#use-a-standard-webcam-app-through-a-loopback-device) on the HP as an ordinary user and displayed live video on four successive runs with the same modules loaded. Cheese also displayed live video, with [intermittent preview stalls](tests/v4l2/README.md#reopening-the-virtual-webcam-with-v4l2loopback-0132).
- **Current scope.** The experimental hardware driver outputs raw 10-bit Bayer (`BA10`). Streaming is opt-in and defaults to a 20-second limit. A supervised test can raise the limit with `stream_seconds`. Normal-boot installation remains unverified. Other Pavilion x2 models and board revisions have no recorded capture result in this repository.

See the [capture procedure and hardware results](tests/v4l2/README.md#result).

## Get started

Clone the repository and enter its checkout.

```sh
git clone https://github.com/neilrichins/intel-atomisp-linux-webcam-driver.git
cd intel-atomisp-linux-webcam-driver
```

On Linux, compare the product number and board name before attempting the driver trial.

```sh
cat /sys/class/dmi/id/product_sku /sys/class/dmi/id/board_name
```

Run the diagnostic from the repository root.

```sh
./tests/check-camera.sh
```

The read-only script requires no administrator privileges. It checks sensor enumeration, driver binding, and video device presence. Use the [board-testing guide](BOARD-TESTING.md) to choose which driver to try and report your results.

## Install the driver

Follow the [supervised installation guide](INSTALL.md) to download the prebuilt test bundle or build the four modules from source, prepare the one-time test boot, capture a first frame, and return to stock Debian. Once installed for the test boot, use the [capture and preview guide](tests/v4l2/README.md) for live scenes and webcam applications.

## Driver and test layout

- The [V4L2 module and capture checker](tests/v4l2/README.md) expose and exercise the video device.
- The [graphics ownership backend](tests/ownership/README.md) patches the Intel `i915` graphics driver to claim the imaging unit and manages its firmware, buffers and power.
- The [MT9M114 sensor module](tests/sensor/README.md) identifies and configures the physical camera.
- The [diagnostic index](tests/README.md) covers the separate registration, firmware, power and interrupt tests.

## Help support more Intel Atom devices

The capture driver is currently restricted to board `815D`. Other Intel Atom tablets and laptops, including other Bay Trail systems, are welcome as candidates. Begin with the [board-testing guide](BOARD-TESTING.md).

- [Report hardware or a test result](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/issues/new?template=hardware-report.md) for a device you can identify or test. Reports from working cameras and from devices with no detected camera are both useful.
- [Volunteer as a tester, contributor, or maintainer](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/issues/new?template=help-with-the-project.md). Tell us what hardware or areas you can help with. You can help review a change or reproduce a result before taking on ongoing maintenance.

See the [contribution guide](CONTRIBUTING.md) for the diagnostic, test reporting, and pull request process.

Code is licensed under GPL-2.0-only.
