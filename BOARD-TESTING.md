# Help test Intel AtomISP on more boards

A read-only hardware report is the first contribution we need from an untested device. We welcome reports from Intel Atom tablets and laptops, including systems where the camera has never worked on Linux.

## Run the diagnostic

Boot your normal Linux installation and run these commands from the repository root. The diagnostic requires no administrator privileges.

```sh
./tests/check-camera.sh
uname -r
```

| What the diagnostic shows | What to do |
| --- | --- |
| `Bay Trail AtomISP PCI device enumerated: yes` | Try EasyNetDev first if its package supports your running kernel. It packages the stock driver for boards that expose the camera processor as a standalone Peripheral Component Interconnect (PCI) device. [EasyNetDev package and kernel compatibility](https://github.com/EasyNetDev/atomisp-6.10-dkms) |
| `AtomISP firmware node under graphics: yes` and `Bay Trail AtomISP PCI device enumerated: no` on HP board `815D` | Use our [supervised installation and rollback guide](INSTALL.md). This is the configuration on which we have verified capture. |
| The processor is under graphics on another board, or the diagnostic leaves the layout unclear | Share a hardware report from the stock system. Start with the diagnostic and leave the HP trial modules unloaded. |

## Share a hardware report

Check for an existing report for your exact model and board. Include the manufacturer and model, board ID, firmware version, Linux distribution and kernel version, and the diagnostic output. If you have tried a camera driver, include its name and whether it detected the sensor, exposed a video device, or delivered a frame. Share redacted text and leave out serial numbers, hostnames, network addresses, full firmware dumps, and camera captures. [Existing reports](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/issues) · [Hardware report form](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/issues/new?template=hardware-report.md)

## Volunteer for a supervised test

If you can help test an unverified board, say so in your report or use the volunteer form. Before a capture trial, contributors can review how the board exposes the processor and verify its sensor, reset wiring, receiver lanes, and power controls. The first capture test should verify one frame and clean shutdown before attempting a stream. [Volunteer form](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/issues/new?template=help-with-the-project.md) · [Contribution guide](CONTRIBUTING.md)
