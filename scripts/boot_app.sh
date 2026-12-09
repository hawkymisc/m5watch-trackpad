#!/bin/sh
# SPDX-License-Identifier: MIT
# Boot the flashed app on a C152 that is sitting in the ROM download mode.
#
# On macOS, opening the USB-Serial/JTAG port (PlatformIO upload's RTS reset,
# serial monitors, pyserial) can leave the ESP32-S3 in "waiting for download"
# instead of running the app (observed 2026-12-07). A watchdog reset from the
# stub does not use the DTR/RTS strap lines, so the app boots normally.
# Usage: scripts/boot_app.sh /dev/cu.usbmodemXXXX
set -eu
port="${1:?usage: boot_app.sh <port>}"
esptool --chip esp32s3 --port "$port" --before no-reset --after watchdog-reset chip-id
