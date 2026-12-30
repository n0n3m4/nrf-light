#!/usr/bin/env bash
# Build the nRF52840 firmware with the nRF Connect SDK toolchain.
#
#   ./build.sh              release, USB off      -> build/, copied to ./light.uf2
#   ./build.sh debug        console on USB CDC ACM (holds the crystal on)
#                                                 -> build-debug/, copied to ./light-debug.uf2
#   ./build.sh [debug] --pristine   after Kconfig/DT changes
#
# Each flavour has its own build directory, so both can build at the same time.
# Any other arguments go to `west build`, except -d, which would override ours.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Which variant depends on what the bootloader's INFO_UF2.TXT says:
#   "SoftDevice: not found"  -> promicro_nrf52840/nrf52840      (app at 0x1000, the default here)
#   "SoftDevice: S140 6.x"   -> promicro_nrf52840/nrf52840/uf2  (app at 0x26000)
board="${BOARD:-promicro_nrf52840/nrf52840}"
build="$here/build"
uf2="$here/light.uf2"
extra=()
if [[ "${1:-}" == "debug" ]]; then
  shift
  build="$here/build-debug"
  uf2="$here/light-debug.uf2"
  extra=(-- -DEXTRA_CONF_FILE=debug.conf)
fi

# west needs to run inside the workspace; the app lives outside it.
cd ~/ncs/v3.3.0
nrfutil toolchain-manager launch --ncs-version v3.3.0 -- \
  west build --no-sysbuild -b "$board" \
  -d "$build" "$here" "$@" "${extra[@]}"

# Every build ends in a flashable UF2 next to this script.
cp "$build/zephyr/zephyr.uf2" "$uf2"
echo "-> $uf2"
