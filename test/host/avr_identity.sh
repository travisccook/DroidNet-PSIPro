#!/usr/bin/env bash
# Part of the DroidNet Driveable-Animation Contract test harness — an additive layer
# bolted onto Neil Hutchison's PSI Pro firmware. Copyright (c) 2026 Travis Cook.
# SPDX-License-Identifier: MIT
#
# The Pro Micro images, held byte-identical. Builds PSIPro and PSIPro-i2c in this tree with the WDP "fw" string
# pinned to 4ee332b (PSI_WDP_FW, scripts/wdp_fw.py: otherwise the commit, and "-dirty", would be in the image)
# and compares the SHA-256 of each firmware.hex with test/host/avr_baseline.sha256.
# Exit 0 when both match; on a mismatch it prints `FAIL: <env> image changed` and both sizes.
#
# The hash depends on the installed toolchain. The baseline records the versions it was made with; when they differ
# from the installed ones this says so, because then "image changed" may only mean "compiler changed".
#
# MOVING THE BASELINE, when a change to the Pro Micro image is meant (a Pro Micro fix, a new look):
#   1. build both envs from the new tree:   PSI_WDP_FW=4ee332b pio run -e PSIPro -e PSIPro-i2c
#   2. rewrite avr_baseline.sha256: per env a line "<sha256 of .pio/build/<env>/firmware.hex>  <env>  <bytes>",
#      and the "# toolchain" line from the versions this script prints with --versions
#   3. say in the commit message why the image moved. Keep PSI_WDP_FW=4ee332b: it is only a label, so the baseline
#      does not chase the commit.
# The same after a toolchain upgrade (then nothing else moves, and the sizes should stay the same).
#
# usage: avr_identity.sh [--versions]       PIO=/path/to/pio overrides the PlatformIO lookup
set -e
cd "$(dirname "$0")"
here="$PWD"
base="$here/avr_baseline.sha256"
root="$here/../.."

PIO="${PIO:-$HOME/.platformio/penv/bin/pio}"
[ -x "$PIO" ] || PIO="$(command -v pio 2>/dev/null || true)"
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1; else shasum -a 256 "$1" | cut -d' ' -f1; fi; }

# The installed versions, as the baseline's "# toolchain" line spells them. PlatformIO keeps them as JSON.
pio_home="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}"
pkg_version() { python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$1" 2>/dev/null || echo "unknown"; }
versions="# toolchain atmelavr=$(pkg_version "$pio_home/platforms/atmelavr/platform.json")"
versions="$versions toolchain-atmelavr=$(pkg_version "$pio_home/packages/toolchain-atmelavr/package.json")"
versions="$versions framework-arduino-avr=$(pkg_version "$pio_home/packages/framework-arduino-avr/package.json")"
if [ "${1:-}" = "--versions" ]; then echo "$versions"; exit 0; fi

if [ -z "$PIO" ] || [ ! -x "$PIO" ]; then
  echo "FAIL: PlatformIO not found (pip install platformio, or PIO=/path/to/pio $0)"; exit 1
fi

export PSI_WDP_FW=4ee332b
# Only this build's hex may be hashed. With PLATFORMIO_BUILD_DIR set the build would go elsewhere, and leave an old one here.
unset PLATFORMIO_BUILD_DIR
for env in PSIPro PSIPro-i2c; do rm -f "$root/.pio/build/$env/firmware.hex"; done
( cd "$root" && "$PIO" run -e PSIPro -e PSIPro-i2c ) > "${TMPDIR:-/tmp}/avr_identity.$$.log" 2>&1 \
  || { cat "${TMPDIR:-/tmp}/avr_identity.$$.log"; rm -f "${TMPDIR:-/tmp}/avr_identity.$$.log"; echo "FAIL: the build failed"; exit 1; }
rm -f "${TMPDIR:-/tmp}/avr_identity.$$.log"

bad=0
for env in PSIPro PSIPro-i2c; do
  hex="$root/.pio/build/$env/firmware.hex"
  want="$(grep -v '^#' "$base" | awk -v e="$env" '$2==e {print $1}')"
  size="$(grep -v '^#' "$base" | awk -v e="$env" '$2==e {print $3}')"
  [ -n "$want" ] || { echo "FAIL: $env has no line in avr_baseline.sha256"; bad=1; continue; }
  [ -f "$hex" ] || { echo "FAIL: the build left no $hex"; bad=1; continue; }
  got="$(sha256 "$hex")"
  if [ "$got" = "$want" ]; then
    echo "      $env image identical ($(wc -c < "$hex" | tr -d ' ') bytes of hex)"
  else
    echo "FAIL: $env image changed"
    echo "      hex size: baseline $size bytes, now $(wc -c < "$hex" | tr -d ' ') bytes"
    echo "      sha256:   baseline $want"
    echo "                now      $got"
    bad=1
  fi
done

if [ "$bad" -ne 0 ]; then
  recorded="$(grep '^# toolchain' "$base" || true)"
  if [ "$recorded" != "$versions" ]; then
    echo "NOTE: the toolchain differs from the baseline's, so the change may be the compiler and not the code:"
    echo "      baseline $recorded"
    echo "      installed $versions"
  fi
  exit 1
fi
