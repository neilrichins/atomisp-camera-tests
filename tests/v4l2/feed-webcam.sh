#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

if (( $# < 3 || $# > 4 )); then
    printf 'Usage: %s SENSOR_DEVICE LOOPBACK_DEVICE BA10_CONVERTER [FRAME_COUNT]\n' "$0" >&2
    exit 2
fi
sensor=$1
loopback=$2
converter=$3
frame_count=${4:-360}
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

# Select every third frame before demosaicing to keep the tablet's CPU load bounded.
v4l2-ctl --device "$sensor" --set-fmt-video=width=640,height=480,pixelformat=BA10 \
    --stream-mmap=4 --stream-poll --stream-count="$frame_count" --stream-to=- |
    "$converter" 3 |
    ffmpeg -hide_banner -loglevel warning -nostdin -filter_threads 1 \
        -f rawvideo -pixel_format bayer_grbg16le -video_size 640x480 -framerate 14 -i pipe:0 \
        -vf format=rgb24,hflip,vflip,format=yuyv422 -c:v rawvideo -threads 1 -f v4l2 "$loopback"
