# AtomISP Video4Linux2 capture trial

This module exposes a root-only Video4Linux2 (V4L2) capture device on HP board `815D`. It offers snapshots and opt-in supervised streaming at 640 × 480 and 1280 × 720. The [release candidate also supports 1280 × 960](#capture-at-1280x960) with `full_height=1`. The device starts in 640 × 480 snapshot mode. The `BA10` format stores each 10-bit green-red-blue-green (GRBG) Bayer sample in a little-endian 16-bit word. At 640 × 480, each row is 1,280 bytes and each frame is 614,400 bytes.

## Build

For setup from a stock Debian boot, follow the [supervised installation guide](../../INSTALL.md).

Prepare the [graphics ownership and raw-copy trial](../ownership/README.md#buffered-640--480-color-bar-capture) and build its patched graphics and AtomISP ownership modules. Set `KERNEL_HEADERS` to the prepared kernel build directory and `I915_BUILD` to the graphics module build directory containing `Module.symvers`. Build the sensor and video modules from this directory using the same compiler and kernel headers as the ownership module.

```sh
sensor_dir=$(cd ../sensor && pwd)
make -C "$KERNEL_HEADERS" M="$sensor_dir" modules
make -C "$KERNEL_HEADERS" M="$PWD" \
    KBUILD_EXTRA_SYMBOLS="$I915_BUILD/Module.symvers $sensor_dir/Module.symvers" modules
```

## Capture and reopen

Use the supervised text-only boot, temporary firmware, separate control connection, watchdog and stock fallback described in the ownership trial. Start with the camera sensor unbound. In a root shell, load the sensor in managed mode with its built-in color bars, then load the video module.

```sh
modprobe videobuf2-vmalloc
modprobe videobuf2-v4l2
insmod ../sensor/mt9m114_id_test.ko reset_gpio=1 managed=1
insmod ./atomisp_vga_v4l2.ko
v4l2-ctl --list-devices
```

Set `node` to the character device listed under `AtomISP VGA diagnostic`. Each invocation opens and closes the device independently.

```sh
v4l2-ctl --device "$node" --get-fmt-video
for output in first.grbg10 second.grbg10; do
    timeout 10s v4l2-ctl --device "$node" --stream-mmap=2 --stream-poll \
        --stream-count=1 --stream-to="$output" || exit 1
    test "$(wc -c < "$output")" -eq 614400 || exit 1
done
rmmod atomisp_vga_v4l2
rmmod mt9m114_id_test
```

Check the kernel log for two completed 24-frame bursts, firmware termination, and verified suspend after each capture. Reboot to the stock entry after the trial. If the kernel reports unverified restoration, use the fallback reboot before another camera operation.

## Capture 720p color bars

Use the supervised boot and load the managed sensor and video modules as in [Capture and reopen](#capture-and-reopen). The snapshot device offers 640 × 480 and 1280 × 720 in 10-bit Bayer format (`BA10`). Select 1280 × 720 with the sensor in its default color-bar mode. The expected row length is 2,560 bytes and the expected payload is 1,843,200 bytes. Close the capture before changing formats.

```bash
v4l2-ctl -d "$node" --list-formats-ext
v4l2-ctl -d "$node" --set-fmt-video=width=1280,height=720,pixelformat=BA10 \
    --stream-mmap=2 --stream-poll --stream-count=1 --stream-to=bars-720p.ba10
test "$(wc -c < bars-720p.ba10)" -eq 1843200
v4l2-ctl -d "$node" --set-fmt-video=width=640,height=480,pixelformat=BA10
```

In the 720p mode, the larger firmware buffers span two second-level page tables in the imaging unit's memory-management unit. [Linux page-table implementation](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/mmu/isp_mmu.c) · [Linux sensor timing table](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/i2c/mt9m114.h)

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, two separate 720p opens returned identical 1,843,200-byte snapshots. Both contained eight complete color bars and all 921,600 valid Bayer samples. In the same supervised boot, the 640 × 480 snapshots taken before and after the 720p opens matched byte for byte, and a subsequent continuous run delivered 60 complete 640 × 480 frames. The kernel verified firmware termination and sensor standby after all five runs. The 720p snapshot path requests one firmware frame per capture.

### Experimental two-frame 720p result

The earlier burst and a two-frame trial both returned one complete 720p color-bar frame. The two-frame trial put both output buffers within one second-level page table and both serial input buffers within another. Tracing showed that firmware consumed both output descriptors and returned only the first. At timeout the receiver capture unit had counted 1,472 long packets and the acquisition unit had counted 736. Check the payload size when reproducing a capture test. In the two-frame trial, `v4l2-ctl` printed `select timeout` and exited with status zero after writing just one frame.

Deferring validation and delivery to userspace until after firmware shutdown gave the same descriptor and packet counts. The first buffer contained all 720 rows. The unreturned second buffer held eight complete rows, and its other 911,360 samples still held their original fill values. The trial withheld both buffers from userspace because the pair did not complete.

A repeat queued both descriptors before the pipeline and sensor started. The packet counts and eight-row cutoff matched the deferred-validation trial. Firmware termination and sensor standby were verified after both captures.

Increasing the configured sensor frame length from 775 to 1,550 and 3,100 lines left the measured interval between matching frame-end notifications at roughly 34–36 milliseconds. All four runs retained the eight-row cutoff. The setting changed, but the timing test requires a measured change in cadence.

Read-only snapshots at each frame-end notification showed where the counters diverged. At the second pair of notifications, the receiver reached 1,472 long packets while acquisition stayed at 736, with its last command and acknowledgement both at `0x00002000`. After shutdown, the last nonzero byte in the first serial input buffer was at position 1,188,099 and in the second at position 13,059, counted from byte one.

A separate sweep set the sensor's minimum and maximum frame-rate controls along with the configured frame length. The 30 and 15 frames-per-second settings reproduced the cutoff. One run at the 7.5 frames-per-second setting returned both descriptors and two matching 720p color-bar frames. The returned frames were 32.9 milliseconds apart. The last nonzero byte was at position 1,188,099 in both serial input buffers. [Linux sensor frame-rate controls](https://code.googlesource.com/linux/torvalds/linux/+/8abc1c8badc11c859bb4ba43211611347e59c55c/drivers/media/i2c/mt9m114.c#949)

Three repeats at the 7.5 frames-per-second setting reproduced the stall. The sensor read back the requested limits each time, while matching frame-end notifications landed 26.6–32.2 milliseconds apart. The tests did not establish a slower output cadence. In all three repeats, only the first descriptor returned and the second output still contained eight complete rows. Firmware termination and sensor standby were verified after every repeat.

### Input packet headers at the 720p stall

Six color-bar captures produced the same two input buffers. Each began with a frame-start word and ended with a frame-end word. The first held 728 long packets and the second held eight. All long packets had data type `0x2b` (10-bit raw Bayer) and a 1,610-byte payload, equivalent to 1,288 packed pixels. The memory records were 1,632 bytes apart. The two packet counts sum to the 736 long packets reported by acquisition at the stall. This establishes how acquisition stored the packets, although the trace did not capture the electrical signal between the sensor and receiver. [Linux input buffer layout](https://sources.debian.org/src/linux/6.1.4-1/drivers/staging/media/atomisp/pci/sh_css_mipi.c)

In the first shorter-window experiment, the sensor read rows 124 through 851 instead of 120 through 855. The color pipeline last-row setting moved from 731 to 723. The programmed output remained 1280 × 720. The comparison used the same imaging-unit build and buffer layout, with 775 configured frame lines and 1,600 clocks per line. It returned two matching 720p frames 36.6 milliseconds apart. Each serial input buffer held 728 long packets bounded by frame markers. [Linux sensor row-window calculation](https://code.googlesource.com/linux/torvalds/linux/+/8abc1c8badc11c859bb4ba43211611347e59c55c/drivers/media/i2c/mt9m114.c#825)

In a separate supervised boot, the shorter window returned both complete frames on all three runs. All six frames matched the established 720p color-bar checksum. The two frames in each pair arrived 27.5–34.8 milliseconds apart. The original-window controls before and after the shortened-window runs both reproduced the eight-row cutoff. Firmware termination and sensor standby were verified after all five runs.

### Experimental live 720p stream

The [720p stream trial patch](720p-stream-trial.patch) contains the tested shorter sensor window, two preloaded output buffers with reuse, and a stream checker that accepts 720p. On board `815D` with Debian kernel `6.1.0-59-amd64`, one live run delivered 88 complete frames in 3.025 seconds, approximately 28.8 frames per second between the first and last frame. All 87 adjacent pairs differed, the video-device sequence showed zero gaps, and the longest interval was 38.7 milliseconds. Aggregate processor utilization over the capture command was 20.3%. The checker compared frames in memory. Stream-off, firmware termination, memory mapping restoration, and sensor standby were verified.

The [historical reproduction instructions](https://github.com/neilrichins/intel-atomisp-linux-webcam-driver/blob/dbbe1b39745ec8db682f77ec38d07eab90a870c5/tests/v4l2/README.md#experimental-live-720p-stream) apply to the original trial checkout. Use [Stream and reopen](#stream-and-reopen) for the integrated driver.

## Capture a live scene

For a lit scene, load the sensor in managed mode with its verified manual exposure. Use this command in place of the sensor `insmod` in the capture procedure above, then repeat the same two independent captures.

```sh
insmod ../sensor/mt9m114_id_test.ko reset_gpio=1 managed=1 scene=1 scene_manual=1
```

Check for `live-scene mode` in the sensor log. The output files contain the raw Bayer mosaic. To view them as color images, demosaic the `BA10` data and rotate the preview 180 degrees if needed for the sensor's mounting orientation. The capture device returns the sensor's native orientation.

### Capture and view a live 720p snapshot

With the same manual sensor settings and the video module in snapshot mode, request 1280 × 720. The video device checks the exposure before starting the imaging unit. The 720p mode accepts 1 through 773 exposure lines. Write a new setting between captures using the [sensor control](../sensor/README.md).

```bash
v4l2-ctl -d "$node" --set-fmt-video=width=1280,height=720,pixelformat=BA10 \
    --stream-mmap=2 --stream-poll --stream-count=1 --stream-to=scene-720p.ba10
test "$(wc -c < scene-720p.ba10)" -eq 1843200

cc -std=c11 -O2 -Wall -Wextra -Werror -pedantic ba10-to-grbg16.c -o /tmp/atomisp-ba10-to-grbg16
/tmp/atomisp-ba10-to-grbg16 --size 1280x720 < scene-720p.ba10 |
    ffmpeg -f rawvideo -pixel_format bayer_grbg16le -video_size 1280x720 -i pipe:0 \
        -vf format=rgb24,hflip,vflip -frames:v 1 -threads 1 scene-720p.png
```

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, three separate 720p live captures each returned 720 complete rows and 921,600 valid Bayer samples. The sensor read back 200, 450, and 200 manual exposure lines with constant analog gain. In the center patch, median green brightness changed from 26 to 56 and back to 25 on the 10-bit scale. A request for 774 lines failed before a firmware or sensor start. The tablet captured live 640 × 480 frames before and after the 720p captures in the same boot. Firmware termination and sensor standby were verified after all five successful captures.

## Stream and reopen

Use the same supervised boot and managed live sensor mode. Load the video module with `continuous=1` and set `node` to the diagnostic device. The managed live sensor requires manual exposure for 720p. Select 1280 × 720 as shown or use 640 × 480. Compile the stream checker from this directory. It compares successive frames in memory, checks their size and timestamps, reports sequence gaps, and explicitly stops the stream. Point the camera at a changing scene.

```sh
cc -std=c11 -O2 -Wall -Wextra -Werror -pedantic check-stream.c -o /tmp/atomisp-check-stream
insmod ./atomisp_vga_v4l2.ko continuous=1
v4l2-ctl -d "$node" --set-fmt-video=width=1280,height=720,pixelformat=BA10
timeout 15s /tmp/atomisp-check-stream "$node" 10
timeout 15s /tmp/atomisp-check-stream "$node" 10
rmmod atomisp_vga_v4l2
rmmod mt9m114_id_test
```

Check for two `STREAMOFF succeeded` reports and two `AtomISP streaming completed` lines with result `0`. Confirm firmware termination and sensor standby after both streams. The default streaming limit is 20 seconds per stream start. The `stream_seconds` module parameter accepts 1 through 90 for supervised tests. The driver reports a queue error if the limit expires. When the application has no buffer queued, the driver discards the frame and leaves a gap in V4L2 sequence numbers.

The `v0.1.0-test.2` modules captured matching reference color-bar snapshots at both resolutions and streamed 75 complete color-bar frames at 1280 × 720 and 60 at 640 × 480. With the same live sensor bind, the device then streamed 347 frames over 12.027 seconds at 1280 × 720, switched to 319 frames over 5.006 seconds at 640 × 480, and returned to 1280 × 720 for 145 frames over 5.006 seconds. None of the live runs reported a sequence gap. The longest gaps in the two 720p runs were 36.4 and 43.5 milliseconds. The capture command used 15.3% and 11.4% aggregate processor time in those runs. All seven captures verified firmware termination, memory mapping restoration, and sensor standby.

For the endurance test, load the video module with `continuous=1 stream_seconds=75` and pass `60` as the checker's duration. This leaves time for stream startup and shutdown. With the released modules and the same sensor bind, the first 1280 × 720 live run delivered 1,728 frames over 60.000 seconds, and a fresh open delivered 1,728 over 60.017 seconds. Both ran at approximately 28.8 frames per second with zero sequence gaps. The longest intervals were 36.8 and 41.3 milliseconds. Aggregate processor utilization was 10.7% and 9.8% during the respective capture commands. Both streams stopped cleanly, with firmware termination, memory mapping restoration, and sensor standby verified.

## Capture at 1280x960

Use the `v0.1.0-rc.1` bundle or build the modules from the same source revision using the [supervised installation guide](../../INSTALL.md). With the managed sensor loaded in its default color-bar mode, load the video module with `full_height=1` and set `node` to the diagnostic device. The 4:3 mode reads 968 active sensor rows and delivers 960 output rows. The driver reports a 2,560-byte row stride and a 2,457,600-byte frame in `BA10`.

```bash
insmod "$MODULES/atomisp_vga_v4l2.ko" full_height=1
v4l2-ctl --list-devices
```

```bash
set -euo pipefail
v4l2-ctl -d "$node" --list-formats-ext
v4l2-ctl -d "$node" --set-fmt-video=width=1280,height=960,pixelformat=BA10 --get-fmt-video
timeout 10s v4l2-ctl -d "$node" --stream-mmap=2 --stream-poll \
    --stream-count=1 --stream-to=bars-1280x960.ba10
test "$(wc -c < bars-1280x960.ba10)" -eq 2457600
printf '%s\n' '0fb70fba511f365136b1af8a9855afbac570544ffce927998df56fb21e79616f  bars-1280x960.ba10' |
    sha256sum --check
```

For live streaming, switch to the [managed manual exposure setup](#capture-a-live-scene) and load the video module with `full_height=1 continuous=1 stream_seconds=75`. Select 1280 × 960 again and run the [stream checker](#stream-and-reopen) for 60 seconds. The software accepts 1 through 995 exposure lines in this mode. The test used 200 lines.

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, three separate 1280 × 960 color-bar snapshots matched byte for byte. All 960 rows contained the expected pattern. The 640 × 480 and 1280 × 720 control snapshots matched their reference checksums. Two separate 1280 × 960 color-bar streams delivered 60 and 90 frames, and every delivered frame matched the snapshot checksum.

The tablet then streamed a live scene at 1280 × 960, switched to 1280 × 720 for 145 frames over 5.003 seconds, and returned to 1280 × 960 for two more opens. The stream checker compared live frames in memory.

| 1280 × 960 run duration | Complete frames | Skipped sequence numbers | Longest frame interval |
| --- | ---: | ---: | ---: |
| 10.025 seconds | 298 | 0 | 54.2 milliseconds |
| 6.006 seconds | 179 | 0 | 55.0 milliseconds |
| 60.011 seconds | 1,779 | 0 | 54.8 milliseconds |

The one-minute run averaged 29.6 frames per second between the first and last frame, with 12.0% aggregate processor utilization during the capture command. Firmware termination, memory mapping restoration, and sensor standby were verified after every capture. See [Preview 1280 × 960 through the loopback](#preview-1280x960-through-the-loopback) for the application-facing capture path.

## Suspend and resume device callbacks

The `v0.1.0-rc.1` bundle completed 13 self-resuming Linux device suspend tests on HP board `815D` with Debian kernel `6.1.0-59-amd64`. The kernel's `pm_test=devices` setting exercises process freezing and the device suspend and resume callbacks in suspend-to-idle (`s2idle`), then returns before entering the low-power idle state.

| Operating mode | Result after the device test |
| --- | --- |
| Idle snapshot device at 640 × 480, 1280 × 720, and 1280 × 960 | All three resolutions produced the same reference color-bar frames before and after the test. |
| Active raw color-bar and live streams at all three resolutions | All six streams delivered complete frames again through the same open device. The longest delivery gap was 6.95–7.47 seconds across the six runs, with skipped sequence numbers while userspace was frozen. |
| Active FFplay loopback preview at 640 × 480 and 1280 × 720, and at both nominal rates at 1280 × 960 | All four previews continued on the same open device and displayed distinct frames after resume. |

Firmware termination, memory mapping restoration, and sensor standby were verified after the captures. The HP returned to its stock boot afterward. Full low-power suspend and hardware wake remain unverified. The tested system exposed only `s2idle` and its real-time clock rejected wake alarms.

## Live color preview with FFplay

Use the supervised streaming setup above. Choose the sensor's built-in color bars to check color conversion or its managed live-scene mode to view the camera. Set `node` to the diagnostic device and run the pipeline from this directory in a Bash shell with access to a graphical display. Capture requires root privileges. FFmpeg and FFplay can run as your desktop user.

```bash
cc -std=c11 -O2 -Wall -Wextra -Werror -pedantic ba10-to-grbg16.c -o /tmp/atomisp-ba10-to-grbg16
sudo -v
set -o pipefail
sudo v4l2-ctl --device "$node" --set-fmt-video=width=640,height=480,pixelformat=BA10 \
    --stream-mmap=4 --stream-poll \
    --stream-count=180 --stream-to=- |
    /tmp/atomisp-ba10-to-grbg16 3 |
    ffmpeg -hide_banner -loglevel warning -f rawvideo -pixel_format bayer_grbg16le \
        -video_size 640x480 -framerate 14 -i pipe:0 \
        -vf format=rgb24,hflip,vflip,format=yuyv422 -c:v rawvideo -threads 1 -f rawvideo pipe:1 |
    ffplay -hide_banner -autoexit -an -f rawvideo -pixel_format yuyv422 \
        -video_size 640x480 -framerate 14 -i pipe:0
```

The helper expands each 10-bit sample to the full 16-bit range and forwards every third frame. That sets the preview near 14 frames per second on the tested hardware. FFmpeg demosaics the Bayer data, rotates the image by 180 degrees for this tablet's mounting orientation, then outputs packed 4:2:2 color (`yuyv422`) to FFplay. The pipe gives FFplay a fixed playback rate. It does not carry the camera's timestamps or expose another webcam device. [Linux Bayer sample layout](https://www.kernel.org/doc/html/v6.1/userspace-api/media/v4l/pixfmt-srggb10.html) · [FFmpeg raw video format](https://ffmpeg.org/ffmpeg-formats.html#rawvideo)

For a remote preview over Secure Shell (SSH), run capture and the helper on the tablet. In the first FFmpeg command, replace `format=yuyv422` at the end of the filter chain with `format=yuvj420p` and replace the output options with `-c:v mjpeg -threads 1 -q:v 5 -f mjpeg pipe:1`. Send only that Motion JPEG stream through standard output over SSH. Feed it to FFplay on the display machine with this decoder pipeline.

```bash
ffmpeg -hide_banner -loglevel warning -f mjpeg -framerate 14 -i pipe:0 \
    -vf format=yuyv422 -c:v rawvideo -threads 1 -f rawvideo pipe:1 |
    ffplay -hide_banner -autoexit -an -f rawvideo -pixel_format yuyv422 \
        -video_size 640x480 -framerate 14 -i pipe:0
```

### Measure and correct white balance

Capture a matte neutral target under the lighting you want to use, with the sensor in [manual exposure mode](../sensor/README.md). Select a well-lit rectangle inside the target and use even coordinates and dimensions. Measure the rectangle in the raw sensor orientation before the preview's 180-degree rotation. The following example samples a rectangle in a capture containing one or more complete frames.

```bash
node ./measure-ba10-patch.mjs "$capture" 320 190 70 84
```

Check the 99th percentiles and clipped-sample counts. Choose a lower exposure if the patch is near the 10-bit maximum of 1,023. Average the two green means, then divide that green average by the red and blue means to calculate their gains. Set the green gain to one. The converter applies the gains to the Bayer samples before demosaicing and clamps values at the 16-bit limit. Check a fresh capture for neutrality and clipping after applying the gains.

To try the correction in the live preview, replace the converter command in the pipeline above with the following. Substitute the gains measured under your own lighting.

```bash
/tmp/atomisp-ba10-to-grbg16 --gains 1.3568 1.0 1.4137 3
```

On HP board `815D`, with the ceiling light-emitting diodes (LEDs) on, the gains above came from a white-paper patch at 350 exposure lines. On two separate captures at 200 and 350 lines, the patch's red and blue means were within 0.12% of the average green level after correction. The sampled patch did not clip. The result is a white-balance measurement for that target and lighting.

### Ceiling-light flicker trial

The HP captured a stationary paper patch at seven manual exposure settings with the ceiling LEDs on and analog gain fixed. Each run discarded 16 startup frames and measured the next 128. For frame variation, the test took the difference between the 95th and 5th percentiles of mean green brightness and divided it by the median. For moving bands, it normalized each frame's row means by its overall brightness, removed each row's time median, averaged the residuals in blocks of 12 rows, and calculated their root-mean-square value.

| Exposure (lines) | Nominal exposure (ms) | Frame variation | Moving-band variation |
| ---: | ---: | ---: | ---: |
| 96 | 2.50 | 0.360% | 0.288% |
| 192 | 5.00 | 0.248–0.357% | 0.194–0.195% |
| 320 | 8.33 | 0.165% | 0.150% |
| 350 | 9.11 | 0.176% | 0.138% |
| 384 | 10.00 | 0.171–0.242% | 0.128–0.131% |
| 420 | 10.94 | 0.184% | 0.130% |
| 480 | 12.50 | 0.127% | 0.120% |

Nominal exposure uses the mode table's 48 MHz pixel clock and 1,250 pixel clocks per line. The manufacturer documents 10 ms as the light-intensity period for typical 50 Hz flicker. The two 384-line runs gave similar moving-band results to the neighboring unclipped settings, with no distinct improvement at 10 ms. At 480 lines, some green samples clipped. This test measures one scene and lighting setup. It gives no evidence that a 50 Hz preset is needed for this setup. Firmware termination and sensor standby were verified after all nine runs. [MT9M114 datasheet, flicker avoidance](https://www.onsemi.com/download/data-sheet/pdf/mt9m114-d.pdf#page=29) · [Linux register definitions](https://codebrowser.dev/linux/linux/drivers/media/i2c/mt9m114.c.html#MT9M114_CAM_SENSOR_CFG_PIXCLK)

## Use a standard webcam app through a loopback device

Start the supervised boot with the managed sensor driver and `atomisp_vga_v4l2.ko continuous=1` as above. Build the BA10 converter and obtain `v4l2loopback` 0.13.2 for the same kernel. Set `loopback_module` to the built module path and load a dedicated virtual device. [Debian Bookworm backports source](https://packages.debian.org/bookworm-backports/source/v4l2loopback)

```bash
sudo insmod "$loopback_module" devices=1 exclusive_caps=1 max_buffers=4 card_label='AtomISP-Webcam'
v4l2-ctl --list-devices
```

Set `sensor` to the `AtomISP VGA diagnostic` device and `loopback` to `AtomISP-Webcam`. Start the bridge in one terminal. It converts BA10 to packed YUYV in userspace and defaults to 640 × 480 with a limit of 360 input frames. Pass `720` as the fourth argument to allow more startup time for Cheese. The camera capture itself requires root. Give the app's user access to the loopback using your distribution's normal video-device permissions.

```bash
sudo bash ./feed-webcam.sh "$sensor" "$loopback" /tmp/atomisp-ba10-to-grbg16 720
```

With `exclusive_caps=1`, the loopback advertises capture support after the bridge starts writing. Once it reports `YUYV` in the capture format, set its advertised rate to match the bridge's nominal 14 frames per second. Use FFplay for repeated previews. [v4l2loopback options](https://github.com/v4l2loopback/v4l2loopback/blob/v0.13.2/README.md) · [FFplay Video4Linux2 input](https://ffmpeg.org/ffmpeg-devices.html#video4linux2_002c-v4l2)

```bash
v4l2-ctl -d "$loopback" --get-fmt-video
sudo v4l2-ctl -d "$loopback" --set-parm=14
ffplay -an -f video4linux2 -input_format yuyv422 -video_size 640x480 -framerate 14 "$loopback"
```

Close the app and let the bridge finish before restarting the preview or unloading the modules. Set the frame rate again after starting each bridge run. Cheese can also open the loopback with `cheese --device="$loopback"`, but its preview can stall after the first frame. [Cheese device selection](https://manpages.debian.org/bookworm/cheese/cheese.1.en.html)

### Preview 1280 × 720 through the loopback

Pass `1280x720` after the input frame count. The bridge converts every second camera frame at this resolution. Start FFplay while the bridge is active. The loopback's advertised rate and FFplay's request are 14 frames per second.

```bash
sudo bash ./feed-webcam.sh "$sensor" "$loopback" /tmp/atomisp-ba10-to-grbg16 540 1280x720
```

```bash
sudo v4l2-ctl -d "$loopback" --set-parm=14
ffplay -an -f video4linux2 -input_format yuyv422 -video_size 1280x720 -framerate 14 "$loopback"
```

In the supervised HP test, FFplay opened the loopback as an ordinary user on an isolated X11 display. It decoded 241 distinct live 1280 × 720 YUYV frames over 16.833 seconds, at about 14.3 frames per second. The longest interval was 244 milliseconds. Aggregate processor utilization during the preview command was 62.6%, including capture, conversion, the loopback writer, and FFplay. No preview frames were saved. The driver verified firmware termination and sensor standby after the producer stopped.

### Preview 1280x960 through the loopback

Use the [1280 × 960 capture setup](#capture-at-1280x960) and load the video module with `full_height=1 continuous=1 stream_seconds=45`. Configure the dedicated loopback as above. The bridge converts every second camera frame and uses a nominal preview rate of 15 frames per second.

```bash
sudo bash ./feed-webcam.sh "$sensor" "$loopback" /tmp/atomisp-ba10-to-grbg16 540 1280x960
```

In another terminal, wait for the capture format to report `YUYV` at 1280 × 960. Set the loopback rate each time the bridge starts.

```bash
v4l2-ctl -d "$loopback" --get-fmt-video
sudo v4l2-ctl -d "$loopback" --set-parm=15
ffplay -an -f video4linux2 -input_format yuyv422 -video_size 1280x960 -framerate 15 "$loopback"
```

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, FFplay ran as an ordinary user with software rendering on an isolated X11 display. The camera switched from 1280 × 960 to 1280 × 720 and back with the same modules loaded. Every measured frame had a distinct checksum.

| Preview run | Frames | Measured rate | Longest frame interval | Aggregate processor utilization |
| --- | ---: | ---: | ---: | ---: |
| 1280 × 960, first open | 237 | 13.58 frames/s | 148 ms | 79.9% |
| 1280 × 720, control | 248 | 14.38 frames/s | 200 ms | 70.9% |
| 1280 × 960, reopened | 247 | 13.64 frames/s | 102 ms | 82.5% |

Processor utilization covers capture, conversion, loopback, and preview together across all cores. All three runs verified firmware termination, memory mapping restoration, and sensor standby. The 1280 × 960 application test used FFplay. No live frames were saved.

#### 1280 × 960 at 10 frames per second

Append `10` to select every third sensor frame before color conversion. Without the rate argument, the 1280 × 960 bridge uses the 15-frame-per-second setting above. Set the loopback and viewer to the same rate as the bridge.

```bash
sudo bash ./feed-webcam.sh "$sensor" "$loopback" /tmp/atomisp-ba10-to-grbg16 540 1280x960 10
```

```bash
v4l2-ctl -d "$loopback" --get-fmt-video
sudo v4l2-ctl -d "$loopback" --set-parm=10
ffplay -an -f video4linux2 -input_format yuyv422 -video_size 1280x960 -framerate 10 "$loopback"
```

For the one-minute preview trial, use `stream_seconds=85` and pass `1920` as the input frame count. This leaves time for FFplay to open the loopback before the measured interval.

On the same HP and Debian kernel, FFplay ran with software rendering for three consecutive trials in one supervised boot. The camera switched to 1280 × 720 between the two 1280 × 960 opens.

| Preview run | Frames over measured duration | Measured rate | Longest frame interval | Aggregate processor utilization |
| --- | ---: | ---: | ---: | ---: |
| 1280 × 960 at 10 fps, first open | 619 over 62.572 s | 9.88 frames/s | 199 ms | 71.1% |
| 1280 × 720 control | 907 over 62.988 s | 14.38 frames/s | 123 ms | 71.5% |
| 1280 × 960 at 10 fps, reopened | 624 over 63.113 s | 9.87 frames/s | 205 ms | 71.8% |

The 10-frame-per-second mode used about the same processor capacity as the 720p control. The earlier 1280 × 960 preview at the nominal 15-frame-per-second setting used 79.9–82.5% in shorter runs. Every measured frame in the new trial had a distinct checksum, and all three runs verified firmware termination, memory mapping restoration, and sensor standby.

### 720p preview processor profile

The same HP and kernel ran three 720p previews in one supervised boot. Each run used the same frame-selection rate, YUYV loopback, and FFplay with software rendering on an isolated X11 display. Processor time is summed across cores, so it can exceed elapsed time. The rotated trial reversed the Bayer sample order before demosaicing and selected the corresponding GBRG input phase. The conventional path rotated the demosaiced image. The two paths produced byte-identical YUYV output on the synthetic color-bar reference. [FFmpeg Bayer pixel formats](https://ffmpeg.org/doxygen/trunk/pixfmt_8h_source.html)

| Run | Bayer converter | FFmpeg bridge | FFplay | Total processor utilization | FFplay frames | Longest frame interval |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Conventional, first | 3.21 CPU s | 10.72 CPU s | 29.87 CPU s | 68.0% | 235 | 138 ms |
| Rotate before demosaicing | 3.53 CPU s | 9.03 CPU s | 33.06 CPU s | 71.4% | 259 | 114 ms |
| Conventional, repeat | 3.05 CPU s | 10.61 CPU s | 32.59 CPU s | 72.2% | 259 | 133 ms |

Both matched 259-frame runs delivered about 14.4 frames per second. The rotated run saved 1.10 CPU-seconds across the converter and bridge. FFplay was the largest measured process, and the difference in total processor utilization was smaller than the spread between the two conventional runs. These results cover software rendering and FFplay's frame instrumentation.

In a separate Cheese reopen test, the rotated feed delivered 225 full 720p frames over 15.545 seconds on the first open, with zero skipped sequence numbers. The second open failed the continuity check on the same virtual device. The physical camera continued streaming during that attempt, and both opens verified firmware termination and sensor standby after capture.

For a longer supervised live preview, load the video module with `continuous=1 stream_seconds=90` and pass `3480` as the bridge's frame count. Keep the one-time boot, watchdog, and stock fallback in place.

With the older Debian `v4l2loopback` 0.12.7 module and the FFmpeg writer, exclusive mode can leave the virtual device without output capability after both clients close. If that happens, unload and reload the dedicated `v4l2loopback` module and recheck its device number. The AtomISP driver and sensor modules can stay loaded.

## Architecture

The video module uses the Linux videobuf2 memory-mapped queue. The [ownership backend](../ownership/byt_pm_backend.c) holds the hardware claim for the capture, validates the firmware's returned descriptors and pixel data, then copies the final frame into the queued V4L2 buffer. The [sensor driver](../sensor/mt9m114_id_test.c) starts the built-in pattern once the AtomISP receiver is ready and returns the sensor to standby during teardown. The ownership backend verifies firmware termination and register restoration before suspending the imaging unit.

In streaming mode the backend validates and delivers frames as firmware returns the descriptors, keeping the camera on until the stop request or an error. It alternates two firmware buffers and copies complete frames into available userspace buffers. Stopping waits for firmware and sensor teardown before returning outstanding buffers to the queue. Applications that require processed pixel formats need additional driver support. [Linux videobuf2 documentation](https://docs.kernel.org/6.1/driver-api/media/v4l2-videobuf2.html)

## Result

On HP board `815D` with Debian kernel `6.1.0-59-amd64`, two separate `v4l2-ctl` opens in one boot each returned one 614,400-byte frame. Both frames contained the same white, yellow, cyan, and green bars. They matched byte for byte, and all 307,200 samples in each frame were within the 10-bit range. The kernel reported 24 of 24 firmware buffers returned per capture, successful firmware termination after the stream-stop timeout, register restoration, and sensor standby. This trial used only the sensor's built-in test pattern.

A separate live-scene trial on the same board and kernel returned two distinct 614,400-byte frames from two separate opens of `/dev/video0` in one boot. Both decoded images showed the scene clearly, and each raw frame contained 307,200 valid samples spanning the full 10-bit range. The kernel confirmed live-scene mode, a complete 24-frame firmware burst, successful firmware termination, and sensor standby for both opens.

The supervised streaming trial used a changing live scene at 640 × 480. The first open delivered 421 frames over 10.012 seconds with a longest inter-frame gap of 29.7 milliseconds. The second delivered 423 frames over 10.010 seconds with a longest gap of 28.1 milliseconds. Every pair of adjacent frames differed and neither run reported a skipped sequence number. Both `STREAMOFF` calls succeeded, firmware termination and sensor standby were verified, and the original snapshot mode then returned a full frame in the same boot.

In a separate color-bar trial on the same board and kernel, a request to capture 2,000 frames hit the default 20-second limit. The imaging unit completed 1,384 frames before the application received a dequeue error. Firmware termination and sensor standby were verified.

The remote preview trial supplied 60 frames at 640 × 480 to FFplay in each mode. FFplay reported zero playback drops for the color bars and one for the live scene. The window showed the four expected sensor bars and visible motion in the live scene. The live image had a green cast with the uncalibrated color conversion. Raw transport stalled over the test connection, and the Motion JPEG pipeline completed both runs. The kernel confirmed firmware termination and sensor standby after both streams.

A separate local webcam test used Debian's `v4l2loopback` 0.12.7 module. On the HP itself, FFplay opened `/dev/video1` as an ordinary user and displayed the color bars and a moving live scene at 640 × 480 in `YUYV`. FFmpeg independently read 25 frames from the device in each mode. All 25 color-bar checksums matched, and all 25 live-scene checksums differed. Firmware termination and sensor standby were verified after both captures.

A short synthetic feed reproduced Cheese 43.0's `No device found` message. With an active synthetic producer, its camera pipeline started about seven seconds after launch. A subsequent hardware trial raised the bridge's input frame limit from 360 to 720. Cheese opened the loopback as an ordinary user and displayed the expected 640 × 480 color bars and a live scene in separate runs. The imaging-unit runs lasted 10.59 and 16.92 seconds, with firmware termination and sensor standby verified after both. Browser compatibility remains unverified.

A separate live repeat verified that Cheese's preview kept refreshing. Cheese started streaming from the loopback about seven seconds after launch. Four samples from the rendered preview, taken at roughly one-second intervals, showed visible scene changes. The imaging unit ran for 17.04 seconds and again verified firmware termination and sensor standby.

## Sustained Cheese preview and reopen results

With `stream_seconds=90`, Cheese received 1,079 complete 640 × 480 frames over 76.13 seconds at about 14 frames per second. After startup, the reported frame sequence had no gaps and the longest interval between delivered frames was 101.7 milliseconds. Rendered preview samples taken about 20 seconds apart showed scene changes.

The physical camera then stopped and restarted three times in the same boot with its modules still loaded. Only the dedicated virtual webcam device was recreated between runs. Cheese received 196 and 197 complete frames over about 13.8 seconds on the first two reopens. On the third, Cheese opened the virtual device and dequeued one frame before its preview stalled. The imaging unit still completed 721 frames over 16.94 seconds during that run. Firmware termination and sensor standby were verified after all four runs.

## Reopening the virtual webcam with v4l2loopback 0.13.2

On the HP's stock kernel, a synthetic FFmpeg feed reproduced the one-frame Cheese stall with the 0.13.2 defaults. With four loopback buffers and a 14 frames per second rate, the first Cheese preview received 132 complete frames and the second stalled after one frame. These tests used an isolated X11 virtual display and left the physical camera idle with its driver modules unloaded.

With the same loopback settings, FFplay received 184 to 203 distinct synthetic frames in each of four runs at about 14 frames per second. The FFmpeg producer and FFplay both closed and reopened the same device between runs. The device returned to output mode after each run and the module stayed loaded.

On HP board `815D` with kernel `6.1.0-59-amd64`, FFplay then received 234, 251, 249 and 251 complete 640 × 480 frames from the live camera over four runs in the same supervised boot. The previews lasted 16.58 to 17.71 seconds at about 14 frames per second, with no interval between delivered frames longer than 154 milliseconds. All camera and loopback modules stayed loaded between runs. Firmware termination and sensor standby were verified after each run. These results cover FFplay on the isolated X11 display. Cheese reopen remains intermittent.

To reproduce the virtual-device test without AtomISP hardware, arrange access to the dedicated loopback as above and replace the bridge command with this 15-second synthetic feed. Start the viewer while the feed is active, then close it and repeat with the same device.

```bash
ffmpeg -hide_banner -loglevel error -nostdin -re \
    -f lavfi -i 'testsrc2=size=640x480:rate=14' -t 15 \
    -vf format=yuyv422 -c:v rawvideo -threads 1 -f v4l2 "$loopback"
```
