#!/usr/bin/env bash
# Copy the last build onto the bootloader's USB drive: ./flash.sh [debug]
#
# Put the board into the bootloader first: short RST to GND twice quickly (or
# tools/light.py bootloader), the LED starts breathing and a NICENANO (or
# similar) volume mounts. The board reboots into the new firmware as soon as
# the copy finishes.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
build="$here/build"
if [[ "${1:-}" == "debug" ]]; then
  shift
  build="$here/build-debug"
fi
cd ~/ncs/v3.3.0
exec nrfutil toolchain-manager launch --ncs-version v3.3.0 -- \
  west flash -d "$build" "$@"
