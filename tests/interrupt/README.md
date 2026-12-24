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
