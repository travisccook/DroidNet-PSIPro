#!/usr/bin/env bash
# Makes the two files of an ESP32 release from a clean checkout, and their entries in manifest.json:
#   PSIPro-qtpys3-<commit>.bin        for updates over the mesh (scripts/relay_update.py)
#   PSIPro-qtpys3-<commit>-full.bin   bootloader, slots and firmware in one, for the first flash over USB
# NOTICES-ESP32.txt goes with them. The Pro Micro entries of the manifest stay as they are.
#
# It commits nothing. DO NOT COMMIT AN IMAGE BEFORE docs/BENCH_ESP32.md HAS PASSED. Until then, name a folder outside
# the repository. When it has passed, change STATUS below.
#
# The environment is fixed: the rollback test image ([env:PSIPro-qtpys3-rollbacktest]) cannot be released with this.
#
# usage: scripts/esp32_release.sh [folder]      default: firmware/      PIO=/path/to/pio overrides the PlatformIO lookup
# Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
set -euo pipefail
STATUS="NEVER FLASHED TO HARDWARE. Built and host-tested only. Bench-test it first: docs/BENCH_ESP32.md."
ENV_NAME=PSIPro-qtpys3

fail() { echo "FAIL: $*" >&2; exit 1; }
root="$(cd "$(dirname "$0")/.." && pwd)"
out="${1:-$root/firmware}"
[ $# -le 1 ] || fail "usage: esp32_release.sh [folder]"
[ -d "$out" ] || fail "$out is not a folder"
out="$(cd "$out" && pwd)"
cd "$root"

clean() {
  local changed
  changed="$(git status --porcelain)" || fail "git status failed"
  [ -z "$changed" ] || { echo "$changed" >&2; fail "the tree has changes ($1). Commit them first: an image is named after its commit"; }
}
clean "before the build"
commit="$(git rev-parse --short=7 HEAD)"

PIO="${PIO:-$HOME/.platformio/penv/bin/pio}"
[ -x "$PIO" ] || PIO="$(command -v pio 2>/dev/null || true)"
[ -n "$PIO" ] || fail "PlatformIO not found (pip install platformio, or PIO=/path/to/pio $0)"

# The notices name what is linked: they have to follow a change of either version.
notices=firmware/NOTICES-ESP32.txt
pin="$(sed -n 's:.*/WCBClient\.git#\([0-9a-f]*\)$:\1:p' platformio.ini)"
platform="$(sed -n 's:^platform = .*/platform-espressif32/releases/download/\([0-9.]*\)/.*:\1:p' platformio.ini)"
core="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' \
        "${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages/framework-arduinoespressif32/package.json")"
[ -n "$pin" ] && grep -qF "commit $pin" "$notices" || fail "$notices is not about the WCB_Client in platformio.ini ($pin)"
grep -qE ", version ${core}\$" "$notices" || fail "$notices is not about the installed Arduino core ($core)"

build="$root/.pio/build/$ENV_NAME"
rm -f "$build/firmware.bin" "$build/firmware.factory.bin"
# Nothing from the caller's environment may change what is built or what it calls itself.
env -u PSI_WDP_FW -u PLATFORMIO_BUILD_FLAGS -u PLATFORMIO_BUILD_SRC_FLAGS -u PLATFORMIO_BUILD_UNFLAGS \
    -u PLATFORMIO_SRC_BUILD_FLAGS -u PLATFORMIO_BUILD_DIR "$PIO" run -e "$ENV_NAME"
touch "$build/firmware.bin"                      # esp32_checks.sh goes by dates; the build has just said it is current
test/host/esp32_checks.sh
clean "after the build"
[ "$(git rev-parse --short=7 HEAD)" = "$commit" ] || fail "the commit changed during the build"

python3 -B - "$build" "$out" "$commit" "$STATUS" "$ENV_NAME" "$core" "$platform" <<'PY'
import datetime, hashlib, json, os, sys

build, out, commit, status, env, core, platform = sys.argv[1:]
sys.path.insert(0, "scripts")
import relay_update as ru


def fail(why):
    sys.exit("FAIL: " + why)


def read(name):
    with open(os.path.join(build, name), "rb") as f:
        return f.read()


app, full = read("firmware.bin"), read("firmware.factory.bin")
try:
    ru.check_image(app, ru.MARKER.encode("ascii"))
except ru.NotAnUpdate as e:
    fail(f"firmware.bin: {e}")
if ru.ROLLBACK_TEST in app or ru.ROLLBACK_TEST in full:
    fail("this is the rollback test image. It is for the bench and never released")
if b"\0" + commit.encode("ascii") + b"\0" not in app:
    fail(f"firmware.bin does not say it is {commit}")
bootloader, partitions = read("bootloader.bin"), read("partitions.bin")
if not (full.startswith(bootloader) and full[0x8000:0x8000 + len(partitions)] == partitions and full[0x10000:] == app):
    fail("firmware.factory.bin is not this bootloader, these partitions and this firmware")

mine = os.path.join(out, "manifest.json")
with open(mine if os.path.exists(mine) else "firmware/manifest.json", encoding="utf-8") as f:
    manifest = json.load(f)
common = {
    "chip": "esp32s3", "mcu": "ESP32-S3", "env": env,
    "status": status, "built": datetime.date.today().isoformat(), "source_commit": commit,
    "board": "PSI Pro with an Adafruit QT Py ESP32-S3 (#5426 or #5700) in place of the Pro Micro",
    "toolchain": f"pioarduino platform-espressif32 {platform}, Arduino core {core}", "notices": "NOTICES-ESP32.txt",
}
files = [
    (f"PSIPro-qtpys3-{commit}.bin", app, "ESP32: update over the mesh",
     {"hardware": "qtpys3", "marker": ru.MARKER, "chip_family": ru.CHIP_FAMILY,
      "update_via": "scripts/relay_update.py (docs/MESH_UPDATES.md). Not for a first flash."}),
    (f"PSIPro-qtpys3-{commit}-full.bin", full, "ESP32: first flash over USB",
     {"flash_address": "0x0",
      "flash_via": "esptool, at 0x0 (docs/ESP32_SETUP.md). Erases the board's mesh settings. Not for an update."}),
]
kept = [a for a in manifest["artifacts"] if a.get("env") != env]
for a in manifest["artifacts"]:
    if a.get("env") == env and a["file"] not in [name for name, *_ in files]:
        print(f"no longer in the manifest: {a['file']}")
for name, data, role, more in files:
    with open(os.path.join(out, name), "wb") as f:
        f.write(data)
    kept.append({"file": name, "role": role, **common, **more, "size_bytes": len(data),
                 "sha256": hashlib.sha256(data).hexdigest()})
    print(f"{os.path.join(out, name)}  {len(data)} bytes")
manifest["artifacts"] = kept
with open(mine + ".new", "w", encoding="utf-8") as f:
    f.write(json.dumps(manifest, indent=2) + "\n")
os.replace(mine + ".new", mine)
print(mine)
PY
[ "$out" = "$root/firmware" ] || cp "$notices" "$out/"
echo "$out/NOTICES-ESP32.txt: pass it on with either image."
echo "$STATUS"
