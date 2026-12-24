# AtomISP camera tests

Reusable Linux diagnostics for built-in cameras that use the Intel Atom Image Signal Processor (AtomISP), starting with Bay Trail systems and the MT9M114 sensor.

## Run the diagnostic

```sh
./tests/check-camera.sh
```

The script uses a standard Linux shell and requires no administrator privileges. It reads kernel device information from sysfs and checks for video devices. A video device may belong to another camera. A successful frame capture is a separate test.

See the [tests README](tests/README.md) for what each check establishes.

## Contributing

Share reusable tests and fixes verified on hardware. Include the kernel version, generic hardware model, and the result of the relevant test. Review each staged change before publishing. Keep hostnames, network addresses, serial numbers, credentials, personal paths, raw logs, firmware dumps, and camera captures out of the repository.

Code is licensed under GPL-2.0-only.
