# AtomISP graphics ownership trial

This test checks whether the Intel graphics driver, `i915`, can claim and release the firmware-described register window for the Intel Atom Image Signal Processor (AtomISP). It applies to HP board `815D` with the Bay Trail camera processor presented as a graphics child in firmware. The opt-in trial checks the off state before claiming the window. It does not power the processor on or access its registers.

## Result

On Debian kernel `6.1.0-59-amd64`, a one-time boot loaded the patched graphics driver and independent ownership module. The graphics driver claimed the window with the processor off. Unbinding the graphics device released the window. Rebinding successfully claimed it again with the processor off. The test used a text-only boot target and a separate initial RAM filesystem. The stock kernel and graphics driver files were preserved.

## Build

With matching kernel sources and headers, set `KERNEL_SOURCE` to an isolated source tree and `KERNEL_HEADERS` to the prepared kernel build directory. Run from this directory:

```sh
patch -d "$KERNEL_SOURCE" -p1 < i915-ownership.patch
driver="$KERNEL_SOURCE/drivers/gpu/drm/i915"
for file in power_model.c power_model.h byt_pm_backend.c byt_pm_backend.h; do
    cp "$file" "$driver/"
done
make -C "$KERNEL_HEADERS" M="$driver" \
    KCFLAGS="-I$driver -I$KERNEL_SOURCE/drivers/gpu/drm" modules
```

The patched `i915.ko` depends on `atomisp_byt_pm_owner.ko`. Include both modules and regenerate the module dependencies in the trial boot image. The test is disabled by default. Enable it for the trial entry with `i915.atomisp_pm_claim=1`. Verify the claim and release messages in the kernel log and the presence or absence of the `atomisp-byt-pm` reservation in `/proc/iomem`. Unbinding graphics can blank the local display, so run the test from a recoverable text-only boot with a separate control connection.

## Architecture

- [Graphics patch](i915-ownership.patch) calls the ownership backend after successful graphics probe and hands ownership back during removal.
- [Ownership backend](byt_pm_backend.c) checks firmware identity and the power controller state and reserves the window. Its separate lifetime allows future graphics removal to retain camera-port settings.
- [Power model](power_model.c) and [userspace tests](power_model_test.c) cover startup, suspend, resume and fault handling with a simulated device. These power-changing paths are outside the verified graphics trial and the patch does not expose them at runtime.

```sh
cc -std=c11 -Wall -Wextra -Werror -pedantic power_model.c power_model_test.c -o /tmp/atomisp-pm-test
/tmp/atomisp-pm-test
```
