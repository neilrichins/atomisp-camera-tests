# Bay Trail AtomISP interrupt tests

These tests check software interrupt dispatch and observe the existing Intel graphics driver's interrupt registers on Bay Trail. Neither test starts the camera processor or enables a camera interrupt.

## Software dispatch

Build with the headers for the running Linux kernel:

```sh
make -C "/lib/modules/$(uname -r)/build" M="$PWD" modules
sudo insmod ./atomisp_irq_dispatch_test.ko
sudo dmesg | grep 'synthetic interrupt delivered' | tail -n 1
sudo rmmod atomisp_irq_dispatch_test
```

The module allocates a software interrupt descriptor, calls the kernel dispatcher, verifies exactly one handler invocation, and releases the descriptor. This tests the dispatch primitive independently of graphics hardware.

## Observe the graphics interrupt registers

On a Bay Trail system using `i915`, run:

```sh
sudo python3 observe-i915.py
```

The observer uses a temporary trace instance to count reads already performed by the graphics driver. It does not read or write device registers itself. If the screen is idle and the result has no samples, refresh the desktop during the five-second observation. No samples means the observation is inconclusive.

## Verified baseline

On a Bay Trail tablet running Debian kernel `6.1.0-59-amd64`, the software handler ran exactly once. During a desktop refresh, the observer captured four reads of the enable register and four reads of the identity register. The camera interrupt bit was clear in all eight samples. The test module and trace instance were removed after the run.

This verifies software dispatch and records the stock driver baseline. A hardware test still needs the graphics driver to route the AtomISP source and an operation that causes the camera processor to generate an interrupt. [Experimental graphics bridge](https://lkml.iu.edu/2111.0/01040.html)

## Graphics handler self-test

The [optional graphics patch](graphics-irq-selftest.patch) targets Linux 6.1.195. It adds a load-time, default-off parameter, `i915.atomisp_irq_test=1`. When enabled on Valleyview, the first handled graphics interrupt dispatches a synthetic child interrupt through a dedicated software descriptor. The patch leaves the AtomISP hardware interrupt mask and processor registers untouched.

Apply the patch with `git apply` from the kernel source root and build the `i915` module against the matching kernel configuration and symbol versions. Keep the stock kernel module and initial RAM filesystem as the default. On an initramfs-tools system that already includes `i915.ko`, a separate newc archive can overlay that exact module path for a one-time boot. Append the archive after the original initial RAM filesystem in the temporary boot entry and add the parameter above to that entry's kernel command line.

Check the kernel log for `AtomISP IRQ test: synthetic child reached from graphics IRQ handler`. One message confirms that the software child handler ran once from the real graphics interrupt handler. A camera-generated interrupt still requires the image processor to be initialised and its source enabled.

Verified on a Bay Trail tablet with Debian kernel `6.1.0-59-amd64`: the patched module loaded through a one-time boot entry, the child handler ran once, and the internal display was reported connected at its normal resolution. The test did not generate a frame or modify firmware.
