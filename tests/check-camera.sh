#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Report only fixed labels and detection states so output can be shared.
set -eu

sensor=no
sensor_driver=no
for device in /sys/bus/i2c/devices/i2c-INT33F0:*; do
    [ -d "$device" ] || continue
    sensor=yes
    if [ -L "$device/driver" ]; then
        sensor_driver=yes
    fi
done

isp_acpi=no
for path in /sys/bus/acpi/devices/*/path; do
    [ -r "$path" ] || continue
    if grep -Fq '.GFX0.ISP0' "$path"; then
        isp_acpi=yes
        break
    fi
done

isp_pci=no
for device in /sys/bus/pci/devices/*; do
    [ -r "$device/vendor" ] && [ -r "$device/device" ] || continue
    [ "$(cat "$device/vendor")" = 0x8086 ] || continue
    case "$(cat "$device/device")" in
        0x0f38|0x0f39) isp_pci=yes; break ;;
    esac
done

video_node=no
for node in /dev/video*; do
    if [ -c "$node" ]; then
        video_node=yes
        break
    fi
done

printf 'MT9M114 sensor enumerated: %s\n' "$sensor"
printf 'MT9M114 sensor driver bound: %s\n' "$sensor_driver"
printf 'AtomISP firmware node under graphics: %s\n' "$isp_acpi"
printf 'Bay Trail AtomISP PCI device enumerated: %s\n' "$isp_pci"
printf 'Video character device present: %s\n' "$video_node"
