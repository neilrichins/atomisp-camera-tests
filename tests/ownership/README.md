# AtomISP graphics ownership trial

This test checks whether the Intel graphics driver, `i915`, can claim and release the firmware-described register window for the Intel Atom Image Signal Processor (AtomISP). It applies to HP board `815D` with the Bay Trail camera processor presented as a graphics child in firmware. The opt-in trial checks the off state before claiming the window. It does not power the processor on or access its registers.

## Result

On Debian kernel `6.1.0-59-amd64`, a one-time boot loaded the patched graphics driver and independent ownership module. The graphics driver claimed the window with the processor off. Unbinding the graphics device released the window. Rebinding successfully claimed it again with the processor off. The test used a text-only boot target and a separate initial RAM filesystem. The stock kernel and graphics driver files were preserved.

## Build

With matching kernel sources and headers, set `KERNEL_SOURCE` to an isolated source tree and `KERNEL_HEADERS` to the prepared kernel build directory. Run from this directory:

```sh
patch -d "$KERNEL_SOURCE" -p1 < i915-ownership.patch
driver="$KERNEL_SOURCE/drivers/gpu/drm/i915"
for file in power_model.c power_model.h byt_pm_backend.c byt_pm_backend.h window_probe.c window_probe.h; do
    cp "$file" "$driver/"
done
make -C "$KERNEL_HEADERS" M="$driver" \
    KCFLAGS="-I$driver -I$KERNEL_SOURCE/drivers/gpu/drm" modules
```

The patched `i915.ko` depends on `atomisp_byt_pm_owner.ko`. Include both modules and regenerate the module dependencies in the trial boot image. The test is disabled by default. Enable it for the trial entry with `i915.atomisp_pm_claim=1`. Verify the claim and release messages in the kernel log and the presence or absence of the `atomisp-byt-pm` reservation in `/proc/iomem`. Unbinding graphics can blank the local display, so run the test from a recoverable text-only boot with a separate control connection.

## Architecture

- [Graphics patch](i915-ownership.patch) calls the ownership backend after successful graphics probe and hands ownership back during removal.
- [Ownership backend](byt_pm_backend.c) checks firmware identity and the power controller state and reserves the window. Its separate lifetime allows future graphics removal to retain camera-port settings.
- [Power model](power_model.c) and [userspace tests](power_model_test.c) cover startup, suspend, resume and fault handling with a simulated device. The ownership patch by itself does not expose the power-changing paths.

```sh
cc -std=c11 -Wall -Wextra -Werror -pedantic power_model.c power_model_test.c -o /tmp/atomisp-pm-test
/tmp/atomisp-pm-test
```

## Supervised power trial

The [power-trial patch](i915-power-trial.patch) applies after the ownership patch. Build both modules again with the same commands. On a dedicated test boot, enable `i915.atomisp_pm_claim=1` and `i915.atomisp_pm_trial=1`. The latter exposes a root-only `atomisp_pm_transition` attribute on the graphics device. It accepts `start`, `suspend`, and `resume`. Verify system responsiveness between operations and capture the kernel log on a second machine. Check that the saved and restored camera-port masks match. The power trial does not enable interrupts, change the reset-mode register, or access the camera register window.

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, a supervised start, suspend, resume, and final suspend completed successfully. The three Camera Serial Interface (CSI) ports were disabled before power-off, and resume verified the original port-disable mask of `0x0`. The tablet responded over Ethernet throughout a 45-second observation after each shutdown. Earlier tests lacked the port-disable step and used a different timing and access sequence, so this trial does not isolate a cause for the earlier hang. Camera capture remains untested.

## Read-only configuration check

The [configuration-trial patch](i915-config-trial.patch) applies after the power-trial patch. It adds `inspect-config` to the same test attribute. Run it after an acknowledged start. It uses the sideband mailbox to read the imaging-unit control register, PCI Command/Status, and the base address. It makes no writes and does not access the camera register window.

On the HP, imaging-unit control returned `0x80000103`, Command/Status returned `0x00100000`, and the base address was zero. Bit 31 of imaging-unit control disables configuration transactions on the primary Intel On-chip System Fabric (IOSF) bus. Bit 30, which disables memory transactions on that bus, was clear. This explains why a check that treated both bits as memory-access restrictions stopped early. It does not establish that the camera register window responds. [Intel register definitions](https://www.intel.co.jp/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=714)

## Single status-register read

The [register-window patch](i915-window-trial.patch) is an alternative to the configuration-trial patch and applies after the power-trial patch. It adds `read-status` to the supervised test attribute. Run it once after an acknowledged start.

The test leaves the primary access flags untouched and requires the memory-disable flag to be clear. It saves the original base address and PCI Command settings, enables memory access with bus mastering disabled, and reads one aligned 32-bit word at offset `0x20000`. It restores Command before restoring the base address. If restoration fails, the backend blocks further camera operations.

On the HP, the read returned `0x000000a0`, matching the documented default for the imaging unit status register. The test verified restoration of both configuration registers. Firmware startup and frame capture still need separate tests. [Intel status register definition](https://www.intel.co.jp/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=847)

Run the window transaction and rollback tests from this directory:

```sh
cc -std=c11 -Wall -Wextra -Werror -pedantic window_probe.c window_probe_test.c -o /tmp/atomisp-window-test
/tmp/atomisp-window-test
```

## Scalar processor data-memory read

Apply the [firmware-state patch](i915-firmware-state-trial.patch) after the register-window patch and rebuild both modules. On the supervised test boot, issue `read-fw-state` once after an acknowledged `start`. The start operation powers the imaging unit. The read uses the same temporary window and requires the scalar processor status at `0x10000` to equal the documented reset value of `0x000000a0`. It then reads a single 32-bit word at window offset `0x3062ac`, the software-state location identified by the [firmware metadata check](../firmware/README.md).

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, the scalar processor reported the reset value and the data-memory read returned `0x00288011`. The transaction restored PCI Command and the base address. The data word was read before firmware initialization, so it only establishes that the address responded. [Intel scalar processor control register and data-memory map](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=840)

## Memory management unit baseline

Apply the [memory management unit (MMU) patch](i915-mmu-trial.patch) after the firmware-state patch and rebuild both modules. On the supervised test boot, issue `read-mmu-bases` once after an acknowledged `start`. The test requires the scalar processor to report its reset status. With bus mastering disabled, it reads the two page-table base registers at `0x70004` for data and `0xa0004` for instruction fetches. The log reports whether each base is zero and omits the physical page numbers. [Intel data MMU register](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=1245) [Intel instruction-cache MMU register](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=1455)

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, both registers reported zero and the transaction restored PCI Command and the base address. This is the baseline before programming a page table. Address translation and device access to system memory still require a test.

The Linux AtomISP driver programs the same page-table base in both units. Each register takes a physical page number. For the scalar processor payload identified by the [firmware metadata check](../firmware/README.md), a page-aligned mapping needs 57 pages of 4 KiB. The initialized data starts at the beginning of the last page. [Linux MMU setup](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/sh_css_mmu.c) [Linux page encoding](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/mmu/sh_mmu_mrfld.c)

## Temporary page-table base readback

Apply the [base-write patch](i915-mmu-base-write-trial.patch) after the MMU baseline patch and rebuild both modules. On the supervised test boot, issue `trial-mmu-bases` once after an acknowledged `start`. The test requires bus mastering to be disabled, the scalar processor to report reset, and both base registers to contain zero. It allocates one zeroed 4 KiB page below 4 GiB. Every page-table entry has its valid bit clear.

The test writes the page number to the data base, checks readback and confirms that the instruction-cache base is still zero, then programs the instruction-cache base and checks both. It restores both bases to zero and verifies the result before releasing the page. If it cannot verify that rollback, the backend enters its fault state and retains the page until reboot. The page number is omitted from the log.

The `window_probe_test.c` cases above also cover successful base readback, invalid input, nonzero baseline registers, mirrored registers, rejected writes and failed rollback. This trial checks register behavior. Hardware address translation and firmware execution are separate tests.

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, both registers accepted the temporary page number and returned to zero. The test also verified restoration of PCI Command and the register-window base address.

## One-page scratch mapping

Apply the [scratch-mapping patch](i915-mmu-scratch-trial.patch) after the base-write patch and rebuild both modules. On the supervised test boot, issue `trial-scratch-mapping` once after an acknowledged `start`. The test allocates a page directory, one second-level table, and one scratch page below 4 GiB. Only the single 4 KiB page beginning at image signal processor (ISP) address `0x1000` is mapped. The scratch page contains a known marker, and the Linux AtomISP invalid-entry value fills the unused entries. [Linux page-table layout](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/include/mmu/isp_mmu.h)

The test holds the scalar processor at reset and bus mastering disabled. It reads the direct memory access (DMA) command status at `0x40000` before and after the base-register transaction and requires the documented idle value `0x00000001`. It restores both bases before releasing the three pages. If it cannot verify that rollback or the final idle state, the backend enters its fault state and retains the pages until reboot. [Intel DMA command status register](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=951)

The Intel register map documents the command status as read-only and describes DMA command streams from the scalar processor and the ISP. The scratch trial does not issue a transfer or prove that the hardware walks the table. [Intel streaming monitor descriptions](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=778)

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, both units accepted the directory's page number and returned to zero. DMA command status was `0x00000001` before and after the trial. The register window also returned to its original state.

## Firmware startup dry run

Apply the [firmware-staging patch](i915-firmware-staging-trial.patch) after the scratch-mapping patch and rebuild both modules. Run the [firmware metadata check](../firmware/README.md) on a trusted local copy of `shisp_2400b0_v21.bin` for the supported release. Make the test copy available at `/lib/firmware/atomisp-camera-tests/shisp_2400b0_v21.bin` on the test system. Remove that copy after the trial. On the supervised test boot, issue `trial-firmware-staging` once after an acknowledged `start` power operation.

The test allocates one directory, one second-level table, and 57 payload pages below 4 GiB. With the central processing unit (CPU), it checks every table entry, the copied payload, and the zero padding on the last page. After both memory management units (MMUs) accept the directory base, it saves, writes, reads back, and restores the six startup words at scalar processor data-memory offset `0x62b0`. These words include an image signal processor (ISP) virtual address of `0x39000` for the initialized data, 760 bytes of initialized data, and 25,644 bytes to clear. It restores both page-table bases and checks that the scalar processor still reports reset and direct memory access (DMA) is idle. [Linux firmware startup configuration](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/runtime/spctrl/interface/ia_css_spctrl_comm.h)

Bus mastering stays disabled throughout. This test leaves firmware execution and device memory translation for a later trial.

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, the 57-page firmware staging test passed. Both page-table base registers returned to zero, all six startup words matched their original values after restoration, and the register-window transaction restored PCI Command and its base address. The scalar processor status remained `0x000000a0` and DMA command status remained `0x00000001`.

## Supervised scalar firmware start

Apply the [firmware-start patch](i915-firmware-start-trial.patch) after the staging patch and rebuild both modules. Use a recoverable one-time boot with an active hardware watchdog, a stock boot fallback, and a live kernel log on a second machine. Use the same temporary local firmware file as in the dry run. Issue `trial-firmware-start` once after the imaging unit acknowledges `start`.

The test uses the verified 57-page payload mapping and one additional zeroed page for the idle firmware group. It verifies the startup words, resets the software-state word to zero, and configures the instruction-cache base and scalar entry address. It invalidates both translation caches and the scalar instruction cache, enables bus mastering with legacy interrupts disabled, and issues one RUN and START sequence. The test allows 500 ms for the firmware to report state `1` (initialized). It sends no sensor or streaming command. [Linux scalar startup](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/runtime/spctrl/src/spctrl.c)

The test resets the scalar processor, checks that the direct memory access (DMA) engine is idle, and disables bus mastering before restoring the startup words and both page-table bases. If it cannot verify quiescence, it keeps the page-table bases and the allocated pages in place until reboot, blocks further camera operations, and leaves the outer PCI Command rollback in effect.

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, the software-state word changed from the host-seeded `0` to `1`. The test confirmed the scalar processor returned to `0x000000a0`, bus mastering was disabled, and the DMA status reported idle in its low four bits. It verified restoration of the startup words, both page-table bases, PCI Command, and the register-window base address. Frame capture remains untested.

## Receiver frame-boundary check

Apply the [frame-observer patch](i915-csi-frame-trial.patch) after the firmware-start patch and rebuild both modules. After the imaging unit acknowledges `start`, issue `observe-csi` in the supervised boot. When the kernel logs that Camera Serial Interface (CSI) port 0 is armed, run the [bounded sensor stream test](../sensor/README.md) from a second shell and unload its module. The observer uses port 0 as a candidate based on the legacy MT9M114 configuration. It enables only the input controller's local start-of-frame and end-of-frame status bits for three seconds. The root interrupt controller and bus mastering remain disabled, and the scalar processor stays at reset. [Linux receiver setup](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/runtime/isys/src/rx.c) [Intel input-system interrupt status](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=1418)

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, the sensor heartbeat advanced by 19 while the receiver was armed. Neither frame boundary appeared on port 0, and the receiver interrupt status read zero. The test verified restoration of the receiver and register-window settings, and the sensor went back to `D3hot`. The result leaves the board's physical lane routing and receiver link setup unresolved.

## Single-lane receiver trial

Apply the [lane-trial patch](i915-csi-lane-trial.patch) after the frame-observer patch and rebuild both modules. After the imaging unit acknowledges `start`, issue `observe-csi-0`, `observe-csi-1`, or `observe-csi-2` in the supervised boot. Each command selects one active data lane on the specified zero-based receiver port, disables the other ports, and checks for frame boundaries during the bounded sensor stream. Start the sensor test only after the selected port reports armed. Allow the sensor to return to standby and unload the sensor module before starting another receiver test.

The trial verifies the temporary physical interface configuration at sideband offset `0xe8`, preserves reserved bits in the port timing registers, and restores both the receiver registers and the original physical interface configuration. A negative result leaves the sensor's physical connection unresolved. [Intel lane control register](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=708) [Linux lane configuration table](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/atomisp_v4l2.c)

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, port 0 reported neither boundary. Port 1 reported both boundaries on a single active lane with the sensor's noncontinuous clock. Receiver status changed from `0x00000000` to `0x00000200`, the receiver's no-header-error indication. The sensor heartbeat advanced by 20 during the port 1 observation. The trial restored the physical interface, receiver registers, and register window. The sensor returned to `D3hot`. Port 2 was unnecessary after port 1 succeeded. No frame pixels were saved.

## Firmware input-buffer handoff

Apply the [buffer-handoff patch](i915-firmware-buffer-handoff-trial.patch) after the lane-trial patch and rebuild both modules. Use the same one-time boot, active watchdog, and temporary firmware copy as for the firmware-start trial. Issue `trial-firmware-buffer-handoff` once after the imaging unit acknowledges `start`.

The test starts the scalar firmware with two additional mapped pages for a port 1 input buffer. It checks the firmware's event queue descriptor, exchanges the documented dummy command through the firmware mailbox, and sends one `MIPI_BUFFERS_READY` event. It checks for the firmware to advance the queue's consumer index. No sensor is started and no capture pipeline is submitted. The firmware-stop and register restoration checks are the same as for the startup trial. [Linux input-buffer handoff](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/sh_css_mipi.c)

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, the mailbox returned `0x00000001` (ready) and the event queue consumer advanced from index `0` to `1`. The test verified scalar reset, bus mastering disabled, and restoration of the startup words, page-table bases and configuration window. Event consumption establishes that the firmware read the notification. A completed frame in the buffer is a separate test.

## Firmware output-buffer queue

Apply the [output-queue patch](i915-firmware-output-queue-trial.patch) after the buffer-handoff patch and rebuild both modules. Use the same one-time boot, active watchdog, and temporary firmware copy as for the firmware-start trial. Issue `trial-firmware-output-queue` once after the imaging unit acknowledges `start`.

The test allocates one page for the firmware's `sh_css_hmm_buffer` descriptor and three pages for a 48 × 48 10-bit raw frame. The Linux driver pads each row to 128 samples and stores each sample in a 16-bit word. The test queues the descriptor's imaging-unit virtual address on thread 0, queue C, then sends one `BUFFER_ENQUEUED` event. It reports both consumer indices and checks the frame's fill pattern after verifying scalar reset and disabled bus mastering. The sensor and capture pipeline stay idle during this test. [Linux queue and buffer layout](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/sh_css_internal.h) [Linux frame allocation](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/runtime/frame/src/frame.c)

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, the event consumer advanced from `0` to `1`. The output queue consumer was still `0` at that point. After firmware stop, all three output pages retained their fill pattern. The notification was delivered, with descriptor dequeue and pixel transfer still to be verified in a running pipeline.

## Buffered 640 × 480 color-bar capture

Apply the [raw-copy patch](i915-firmware-copy-trial.patch) after the output-queue patch and rebuild both modules. Build the [sensor test module](../sensor/README.md) for the same kernel. Use a one-time text-only boot with the tested firmware, a separate control connection, an active 30-second watchdog, and a fallback to the stock boot entry. This trial uses port 1 on HP board `815D` and the verified active-low sensor reset wiring.

After an acknowledged `start`, run the following in a Bash root shell. Set `transition` to the graphics device's `atomisp_pm_transition` attribute and `sensor_module` to the built `mt9m114_id_test.ko`. The sensor must be unbound before the trial. Leave `small_frame` at its default so the sensor emits 640 × 480.

```bash
cursor=$(journalctl -k -b -n1 --no-pager --show-cursor | sed -n 's/^-- cursor: //p')
test -n "$cursor" && test -w "$transition" && test -r "$sensor_module" || exit 1
(printf '%s\n' trial-firmware-copy-vga > "$transition") &
capture=$!
if grep -m1 'AtomISP raw-copy receiver ready for the bounded sensor test' \
    < <(timeout 3s journalctl -k -b --after-cursor="$cursor" --no-pager -f -o cat); then
    if insmod "$sensor_module" reset_gpio=1 stream_test=1 stream_observe_ms=1600; then
        rmmod mt9m114_id_test
    fi
fi
wait "$capture"
```

The test allocates two input buffers and one output buffer. It checks the returned descriptor address and validates every active 10-bit sample in the output after scalar reset and bus-master disable. Kernel messages report the receiver, acquisition and queue positions. The `color-bar row` messages contain a 64 × 48 preview sampled in adjacent Bayer tiles from the output buffer. [Linux input system initialization](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/runtime/isys/src/isys_init.c) [Linux frame allocation](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/runtime/frame/src/frame.c)

On Debian kernel `6.1.0-59-amd64`, the firmware signaled output completion and returned the exact queued descriptor. All 480 rows and 307,200 samples passed validation, spanning values 0 through 1023. The receiver reported `0x200` with no frame synchronization or frame data errors. In the 48 × 48 comparison, 36 rows were written and the output descriptor was never returned.

The firmware still consumed the stream-stop request without clearing its stage count. The test reports that timeout even if the frame passed validation. After a successful buffer return and stop acknowledgement, the test sends Linux's firmware-termination mailbox command. The firmware reported its terminated state, and the scalar processor, image signal processor, and direct memory access engine all reported idle before hardware reset. The reset and register rollback still run as part of the trial. A separate `read-mmu-bases` check confirmed both page-table bases were zero, and `suspend` completed before reboot to the stock kernel. If the kernel reports unverified restoration, use the fallback reboot before issuing another camera operation. [Linux firmware termination](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/sh_css.c)

### Two buffers in one session

Replace `trial-firmware-copy-vga` with `trial-firmware-copy-vga-pair` in the same supervised command. The test queues a second descriptor with independent frame storage only after the firmware returns and acknowledges the first. It checks both returned descriptor addresses and validates each frame's samples separately. The preview rows come from the first frame.

On the same HP and kernel, both descriptors matched. Each frame contained 480 complete rows and 307,200 valid samples. The receiver reported `0x200`. The stage count again timed out during stream-stop, then firmware termination reported the expected idle state before cleanup.

### Bounded 24-frame burst

Replace `trial-firmware-copy-vga` with `trial-firmware-copy-vga-burst` in the same supervised command. The two descriptors alternate. The test validates each frame after its buffer is returned and refills both the frame's marker and descriptor before that buffer can be handed back to firmware. The `raw-copy burst completed` line reports the count and the elapsed time between the first and last descriptor acknowledgements.

On the HP, all 24 descriptors returned in the expected order, and all 480 rows of each frame passed validation. The first and last acknowledgements were approximately 329 milliseconds apart. The receiver reported `0x200`. Stream-stop still timed out and firmware termination reached the expected idle state before the reset and register rollback.

### Restart without rebooting Linux

After the sensor module has been unloaded and the log confirms firmware termination and register restoration, issue `read-mmu-bases` and check that both page-table bases are zero. Issue `suspend`, wait for the verified shutdown, then issue `resume` and wait for the verified port-mask restore. Run the bounded color-bar capture again in the same boot.

On the HP, this sequence returned another complete 640 × 480 frame. It verifies restart after an imaging-unit power cycle in the same Linux session.

### Opt-in live-scene export

For a live scene, use `trial-firmware-copy-vga-scene` and add `scene=1 scene_manual=1` to the sensor module command. Use a lit subject and the same supervised boot. Mount the kernel debug filesystem (debugfs) at `/sys/kernel/debug` if it is absent. After the capture and reset, read `/sys/kernel/debug/atomisp_scene_raw` as root. The file is read-only and available for one export per driver lifetime. It contains 614,400 bytes of unpacked 10-bit green-red-blue-green (GRBG) Bayer data, one little-endian 16-bit word per sample. The test saves the final frame from a 24-frame burst and logs validation statistics without dumping live-scene pixels. [Linux Bayer sample layout](https://www.kernel.org/doc/html/v6.1/userspace-api/media/v4l/pixfmt-srggb10.html)

The HP returned and exported an identifiable 640 × 480 scene under room lighting. The 450-line integration time and gain code `0x1060` were confirmed by sensor readback. The stream-stop event still timed out and firmware termination reached idle before reset. Reboot to the stock entry after a supervised capture to release the diagnostic file and trial modules.
