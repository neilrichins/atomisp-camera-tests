# Camera diagnostics

[`check-camera.sh`](check-camera.sh) reports whether Linux enumerated the MT9M114 sensor and bound its driver. It checks for the AtomISP firmware node under graphics and for a Bay Trail AtomISP Peripheral Component Interconnect (PCI) device. It also checks for any video character device.

The script returns fixed yes-or-no labels. It does not open or record from a camera. A missing video device confirms that applications have no video node to open. Firmware enumeration alone does not verify the physical sensor.

The [firmware registration test](registration/README.md) is a temporary kernel module for checking the next stage on Bay Trail systems that expose the camera processor beneath the graphics device.

The [firmware metadata check](firmware/README.md) validates the ISP2400 binary layout and reports the scalar processor's startup addresses without accessing the device.

The [sensor identification test](sensor/README.md) checks whether an MT9M114 sensor answers on its control bus and reports the expected chip ID.

The [interrupt tests](interrupt/README.md) check isolated software dispatch and observe the stock graphics driver's interrupt registers without changing device registers.

The [power-controller test](power/README.md) checks and optionally cycles an idle Bay Trail AtomISP through its power controller.

The [graphics ownership trial](ownership/README.md) verifies that the patched graphics driver can claim, release, and reclaim the camera processor's register window while the processor stays off.

The [Video4Linux2 capture trial](v4l2/README.md) exposes snapshots and supervised streaming through a video device for standard Linux tools.
