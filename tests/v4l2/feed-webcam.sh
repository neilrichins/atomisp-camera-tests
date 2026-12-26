#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

if (( $# < 3 || $# > 6 )); then
    printf 'Usage: %s SENSOR_DEVICE LOOPBACK_DEVICE BA10_CONVERTER [FRAME_COUNT] [640x480|1280x720|1280x960] [10|15 for 1280x960]\n' "$0" >&2
    exit 2
fi
sensor=$1
loopback=$2
converter=$3
frame_count=${4:-360}
size=${5:-640x480}
rate=14
case "$size" in
    640x480) converter_args=(3) ;;
    1280x720) converter_args=(--size "$size" 2) ;;
    1280x960)
        case "${6-15}" in
            10) converter_args=(--size "$size" 3); rate=10 ;;
            15) converter_args=(--size "$size" 2); rate=15 ;;
            *) printf 'Expected a preview rate of 10 or 15 at 1280x960.\n' >&2; exit 2 ;;
        esac
        ;;
    *) printf 'Expected 640x480, 1280x720 or 1280x960.\n' >&2; exit 2 ;;
esac
if (( $# == 6 )) && [[ "$size" != 1280x960 ]]; then
    printf 'The preview rate argument requires 1280x960.\n' >&2
    exit 2
fi
if [[ ! "$frame_count" =~ ^[1-9][0-9]*$ ]]; then
    printf 'Frame count must be a positive integer.\n' >&2
    exit 2
fi
if [[ ! -c "$sensor" || ! -c "$loopback" || "$sensor" -ef "$loopback" || ! -x "$converter" ]]; then
    printf 'Expected two distinct video devices and an executable BA10 converter.\n' >&2
    exit 2
fi

# Check both names before opening a device for output.
if ! grep -Fxq 'AtomISP VGA diagnostic' "/sys/class/video4linux/${sensor##*/}/name" ||
   ! grep -Fxq 'AtomISP-Webcam' "/sys/class/video4linux/${loopback##*/}/name"; then
    printf 'Expected the AtomISP capture device and an AtomISP-Webcam loopback.\n' >&2
    exit 2
fi

width=${size%x*}
height=${size#*x}
format=$(LC_ALL=C v4l2-ctl --device "$sensor" \
    --set-fmt-video="width=$width,height=$height,pixelformat=BA10" --get-fmt-video)
if ! grep -Eq "Width/Height[[:space:]]*:[[:space:]]*$width/$height$" <<<"$format" ||
   ! grep -Eq "Pixel Format[[:space:]]*:[[:space:]]*'BA10'" <<<"$format"; then
    printf 'The capture device did not select %s in BA10.\n' "$size" >&2
    exit 1
fi

# Select frames before demosaicing to limit processor use.
v4l2-ctl --device "$sensor" --stream-mmap=4 --stream-poll --stream-count="$frame_count" --stream-to=- |
    "$converter" "${converter_args[@]}" |
    ffmpeg -hide_banner -loglevel warning -nostdin -filter_threads 1 \
        -f rawvideo -pixel_format bayer_grbg16le -video_size "$size" -framerate "$rate" -i pipe:0 \
        -vf format=rgb24,hflip,vflip,format=yuyv422 -c:v rawvideo -threads 1 -f v4l2 "$loopback"
