# Contributing to the AtomISP Linux camera driver

We welcome hardware reports, repeat testing, documentation, driver changes, and ongoing maintainers. A report that shows where a device stops working is useful even if Linux has never captured a frame from it.

## Test or report a device

Start with the [board-testing guide](BOARD-TESTING.md) to choose the first step for your system.

1. Check [existing issues](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/issues) for your retail model and system board. Add an independent result to a matching issue if one exists.
2. Run the read-only diagnostic on your normal Linux boot. It needs no administrator privileges and prints only fixed labels and detection states.

   ```sh
   ./tests/check-camera.sh
   uname -r
   ```

3. Open a [hardware and test report](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/issues/new?template=hardware-report.md). Include the manufacturer and retail model, product number and board ID if known, Intel Atom processor model, Linux distribution and kernel version, and the diagnostic output. If you have the camera sensor name, Advanced Configuration and Power Interface (ACPI) device ID, or Peripheral Component Interconnect (PCI) device ID, include those too. Indicate the capture test you ran and what it actually returned.
4. For the verified HP board, use the [supervised capture instructions](tests/v4l2/README.md). For other boards, share the stock-kernel report first so contributors can compare camera enumeration, sensor identity, and board-specific wiring before proposing a hardware trial. The current driver checks for board `815D` before using its hardware settings.

Record which stage succeeded. Sensor enumeration, a video device, a returned image, and a stream that can stop and reopen are separate milestones. Share only relevant, redacted text. Leave out hostnames, network addresses, serial numbers, credentials, personal paths, full system logs, firmware dumps, and camera captures.

## Contribute code or documentation

- Discuss board-specific behavior or a larger driver change in an issue before proposing a patch.
- Open a pull request from your fork and link the relevant issue when there is one. Describe the affected hardware and kernel, what you changed, and which offline or hardware checks ran. Label any behavior you did not verify.
- For a new hardware match, describe how the firmware presents the imaging unit and which sensor and power or reset wiring the change relies on. Include evidence from the relevant test stage. Keep the existing HP board behavior covered.
- See the [diagnostic index](tests/README.md) for the test stages and the [ownership backend notes](tests/ownership/README.md) for the register and power checks.

## Volunteer as a tester or maintainer

Open a [help with the project issue](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/issues/new?template=help-with-the-project.md) with the hardware you can access, your areas of interest, and how you would like to help. Useful starting points include reviewing hardware reports, reproducing a capture and reopen result, reviewing patches, and keeping compatibility documentation current. If you are interested in ongoing maintenance, say which area you would like to own. Use the issue to agree on a first task and the scope of any maintainer role with the repository owners.
