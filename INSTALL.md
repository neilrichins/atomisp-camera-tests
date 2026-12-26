# Install the Intel AtomISP driver for a supervised test boot

The verified setup is the HP Pavilion x2 Detachable 10-n053na, board `815D`, running Debian 12 with kernel `6.1.0-59-amd64` from source package `linux 6.1.195-1`. Use the graphics, ownership, sensor, and Video4Linux2 (V4L2) modules for that exact kernel. The supervised setup uses a separate initial RAM filesystem (initramfs) and a one-time GRand Unified Bootloader (GRUB) entry. A permanent desktop installation has not been verified. [Debian kernel source and packages](https://packages.debian.org/source/bookworm/linux)

Before starting, confirm that you can select the stock Debian entry at the physical console and connect from another computer using Secure Shell (SSH). The verified setup used an active 30-second hardware watchdog. The test modules must be loadable under the machine's module-signature policy. Stop if your boot configuration, kernel build, or board differs from this procedure.

## 1. Obtain the four modules and firmware

### Use the prebuilt release candidate bundle

Download the module archive and `SHA256SUMS` from the [GitHub release candidate](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/releases/tag/v0.1.0-rc.1). In the download directory, verify the archive before extracting it.

```bash
archive=atomisp-v0.1.0-rc.1-6.1.0-59-amd64.tar.gz
sha256sum --strict --check <(awk -v archive="$archive" '$2 == archive' SHA256SUMS) &&
    tar -xzf "$archive"
```

Set `MODULES` to the absolute path of the extracted `atomisp-v0.1.0-rc.1-6.1.0-59-amd64` directory. Verify the four extracted modules with `(cd "$MODULES" && sha256sum --strict --check MODULES.sha256)`. Obtain a trusted copy of `shisp_2400b0_v21.bin` separately and check its release with the [firmware metadata tool](tests/firmware/README.md). Continue to [Prepare a separate boot image](#2-prepare-a-separate-boot-image).

### Build from source

Use an x86-64 build machine with Git, Make, the kernel build tools, and the matching Debian kernel headers. The verified build used GNU Compiler Collection (GCC) 13. On a Debian build host, install `build-essential`, `patch`, `libelf-dev`, and `linux-headers-6.1.0-59-amd64` from the archive that provides the matching kernel. With a matching `deb-src` entry enabled, run `apt-get source linux=6.1.195-1` to extract the source. The Debian snapshot archive preserves package versions that have left the mirrors. [Debian snapshot archive](https://snapshot.debian.org/package/linux/6.1.195-1/)

Set `KERNEL_SOURCE` to an absolute path to the freshly extracted Debian source tree and `KERNEL_HEADERS` to the prepared header directory for `6.1.0-59-amd64` containing `Module.symvers`. On Debian with the matching headers installed, the usual path is `/lib/modules/6.1.0-59-amd64/build`. Run the following in Bash from the repository root.

```bash
set -euo pipefail
repo=$PWD
driver="$KERNEL_SOURCE/drivers/gpu/drm/i915"
compiler=${CC:-gcc-13}
test -r "$KERNEL_HEADERS/Module.symvers"
path_flags="-ffile-prefix-map=$KERNEL_SOURCE=linux -ffile-prefix-map=$repo=atomisp"
path_flags+=" -ffile-prefix-map=$(dirname "$KERNEL_HEADERS")=kernel-headers"

for step in ownership power-trial window-trial firmware-state-trial \
    mmu-trial mmu-base-write-trial mmu-scratch-trial firmware-staging-trial \
    firmware-start-trial csi-frame-trial csi-lane-trial \
    firmware-buffer-handoff-trial firmware-output-queue-trial firmware-copy-trial; do
    patch --batch --forward --fuzz=0 -d "$KERNEL_SOURCE" -p1 \
        < "$repo/tests/ownership/i915-$step.patch"
done

cp "$repo/tests/ownership"/{power_model.c,power_model.h,byt_pm_backend.c,byt_pm_backend.h,window_probe.c,window_probe.h} "$driver/"
make -C "$KERNEL_HEADERS" M="$driver" CC="$compiler" \
    KCFLAGS="$path_flags -I$driver -I$KERNEL_SOURCE/drivers/gpu/drm" modules
make -C "$KERNEL_HEADERS" M="$repo/tests/sensor" CC="$compiler" KCFLAGS="$path_flags" modules
make -C "$KERNEL_HEADERS" M="$repo/tests/v4l2" CC="$compiler" \
    KCFLAGS="$path_flags" KBUILD_EXTRA_SYMBOLS="$driver/Module.symvers $repo/tests/sensor/Module.symvers" modules
```

Copy `i915.ko`, `atomisp_byt_pm_owner.ko`, `mt9m114_id_test.ko`, and `atomisp_vga_v4l2.ko` to a working directory on the tablet. Obtain a trusted copy of `shisp_2400b0_v21.bin` and check its release with the [firmware metadata tool](tests/firmware/README.md).

## 2. Prepare a separate boot image

On the tablet, set `MODULES` to the absolute path of the directory containing the four built modules and `FIRMWARE` to the checked firmware file. The tablet needs `initramfs-tools-core`, `kmod`, `cpio`, and `v4l-utils`. Run the following in Bash as root with the stock kernel booted. Keep the working-directory path for cleanup after the reboot.

```bash
set -euo pipefail
release=6.1.0-59-amd64
stock="/boot/initrd.img-$release"
trial="$stock-atomisp-window"
test "$(uname -r)" = "$release"
test "$(cat /sys/class/dmi/id/board_name)" = 815D
test "$(cat /sys/class/watchdog/watchdog0/state)" = active
test "$(cat /sys/class/watchdog/watchdog0/timeout)" = 30
test -z "$(grub-editenv /boot/grub/grubenv list)"
for path in "$trial" /boot/grub/custom.cfg /lib/firmware/atomisp-camera-tests \
    /etc/systemd/system/atomisp-window-trial.{timer,service}; do
    test ! -e "$path"
    test ! -L "$path"
done
for module in i915 atomisp_byt_pm_owner mt9m114_id_test atomisp_vga_v4l2; do
    test "$(modinfo -F vermagic "$MODULES/$module.ko" | cut -d' ' -f1)" = "$release"
done
printf '%s  %s\n' 3847b95fb9f1f8352c595ba7394d55b33176751372baae17f89aa483ec02a21b "$FIRMWARE" \
    | sha256sum -c -

work=$(mktemp -d /var/tmp/atomisp-install.XXXXXXXX)
printf 'Working directory: %s\n' "$work"
sha256sum "$stock" > "$work/stock.sha256"
unmkinitramfs "$stock" "$work/unpacked"
root="$work/unpacked"
if test -d "$root/main/usr/lib/modules/$release"; then root="$root/main"; fi
module_dir="usr/lib/modules/$release"
graphics_dir="$module_dir/kernel/drivers/gpu/drm/i915"
test -f "$root/$graphics_dir/i915.ko"
mkdir -p "$work/overlay/$graphics_dir"
for module in i915 atomisp_byt_pm_owner; do
    install -m 0644 "$MODULES/$module.ko" "$work/overlay/$graphics_dir/$module.ko"
    install -m 0644 "$work/overlay/$graphics_dir/$module.ko" "$root/$graphics_dir/$module.ko"
done
depmod -b "$root" "$release"
modprobe -d "$root" -S "$release" --show-depends i915 | tee "$work/i915-dependencies"
awk '
    $2 ~ /\/atomisp_byt_pm_owner\.ko$/ { owner = NR }
    $2 ~ /\/i915\.ko$/ { graphics = NR }
    END { exit !(owner && graphics && owner < graphics) }
' "$work/i915-dependencies"
cp "$root/$module_dir"/{modules.dep,modules.dep.bin} "$work/overlay/$module_dir/"
(cd "$work/overlay" && find . -print0 | cpio --null -o -H newc --quiet) > "$work/overlay.cpio"
cat "$stock" "$work/overlay.cpio" > "$work/trial.img"
install -m 0600 "$work/trial.img" "$trial"
install -D -m 0644 "$FIRMWARE" /lib/firmware/atomisp-camera-tests/shisp_2400b0_v21.bin
```

Check that `modprobe --show-depends` listed `atomisp_byt_pm_owner.ko` before `i915.ko`. The firmware directory name is part of the driver lookup path.

## 3. Boot once and check a frame

Continue as root on the tablet. In `/boot/grub/custom.cfg`, duplicate the working Debian boot entry for `6.1.0-59-amd64` from `/boot/grub/grub.cfg`. Preserve its disk search, kernel path, root filesystem arguments, and any early initramfs files. Give the duplicate a unique title and append `--id atomisp-window-trial` to its `menuentry` line before the opening brace, replacing the original entry's ID option. Change its main initramfs path to the trial image alongside the original. Append these arguments to the duplicate's kernel line.

```text
i915.atomisp_pm_claim=1 i915.atomisp_pm_trial=1 atomisp_window_trial=1 systemd.unit=multi-user.target systemd.wants=atomisp-window-trial.timer
```

The stock entry must remain the default. Create the following two systemd unit files to request a return to the stock entry seven minutes after the trial starts.

**`/etc/systemd/system/atomisp-window-trial.timer`**

```ini
[Unit]
Description=Return from the AtomISP test boot
ConditionKernelCommandLine=atomisp_window_trial=1

[Timer]
OnBootSec=7min
AccuracySec=1s
```

**`/etc/systemd/system/atomisp-window-trial.service`**

```ini
[Unit]
Description=Reboot to the stock Debian entry after the AtomISP trial
ConditionKernelCommandLine=atomisp_window_trial=1

[Service]
Type=oneshot
ExecStart=/usr/bin/systemctl --no-block reboot
```

Validate files before scheduling the one-time boot. [Debian grub-reboot manual](https://manpages.debian.org/bookworm/grub2-common/grub-reboot.8.en.html) · [systemd timer documentation](https://www.freedesktop.org/software/systemd/man/latest/systemd.timer.html)

```bash
set -euo pipefail
grub-script-check /boot/grub/custom.cfg
systemd-analyze verify /etc/systemd/system/atomisp-window-trial.{timer,service}
systemctl daemon-reload
grub-reboot atomisp-window-trial
grub-editenv /boot/grub/grubenv list
```

Continue only if GRUB reports `next_entry=atomisp-window-trial`. Reboot, reconnect over SSH, and check the trial marker, loaded ownership module, watchdog, and timer. Reload `MODULES` with the same absolute path in your new shell.

```bash
set -euo pipefail
grep -qw atomisp_window_trial=1 /proc/cmdline
test -d /sys/module/atomisp_byt_pm_owner
test "$(cat /sys/class/watchdog/watchdog0/state)" = active
systemctl is-active --quiet atomisp-window-trial.timer
journalctl -k -b --no-pager -g 'AtomISP ownership claimed'
modprobe videobuf2-vmalloc
modprobe videobuf2-v4l2
modprobe videodev
insmod "$MODULES/mt9m114_id_test.ko" reset_gpio=1 managed=1
insmod "$MODULES/atomisp_vga_v4l2.ko"
v4l2-ctl --list-devices
```

From the listing, set `node` to the device under `AtomISP VGA diagnostic`. Capture one 640 × 480 color-bar frame and check the byte count.

```bash
set -euo pipefail
v4l2-ctl -d "$node" --get-fmt-video
timeout 10s v4l2-ctl -d "$node" --stream-mmap=2 --stream-poll \
    --stream-count=1 --stream-to=bars.ba10
test "$(wc -c < bars.ba10)" -eq 614400
journalctl -k -b --no-pager -g 'firmware termination|sensor standby|unverified'
```

Check for successful firmware termination and verified sensor standby. If restoration is unverified, return to the stock boot before doing another camera operation. See the [capture guide](tests/v4l2/README.md) for snapshots, raw streaming, and preview applications and the [1280 × 960 procedure](tests/v4l2/README.md#capture-at-1280x960) for the opt-in full-height mode.

## 4. Return to stock and remove the test files

When the trial ends, reboot into the stock entry. If the machine hangs before the fallback timer starts, use the physical console to restart into the stock entry. Verify the trial marker is absent and confirm that the original initramfs matches the recorded checksum before removing the files created above. Run this as root after setting `work` to the working directory printed in step 2.

```bash
set -euo pipefail
if grep -qw atomisp_window_trial=1 /proc/cmdline; then
    echo 'Boot stock Debian before removing trial files.' >&2
    exit 1
fi
sha256sum -c "$work/stock.sha256"
grub-editenv /boot/grub/grubenv unset next_entry
rm -- /boot/initrd.img-6.1.0-59-amd64-atomisp-window /boot/grub/custom.cfg \
    /etc/systemd/system/atomisp-window-trial.{timer,service} \
    /lib/firmware/atomisp-camera-tests/shisp_2400b0_v21.bin
rmdir -- /lib/firmware/atomisp-camera-tests
systemctl daemon-reload
```
